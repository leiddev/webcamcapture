// Linux ALSA audio capture implementation
#include "audio_capture_interface.h"
#include "alsa_capture.h"
#include <iostream>
#include <alsa/asoundlib.h>

ALSACapture::ALSACapture(int deviceIndex)
    : AudioCaptureImpl(deviceIndex), pcm_(nullptr), sampleRate_(16000), channels_(1), frameSize_(1024), isDeviceError_(false) {}

ALSACapture::~ALSACapture() { close(); }

bool ALSACapture::open(int deviceIndex) {
    close();

    int err;
    snd_pcm_t* pcm_handle = nullptr;

    char name[128] = "default";
    if (deviceIndex >= 0) {
        snprintf(name, sizeof(name), "hw:%d", deviceIndex);
    }

    err = snd_pcm_open(&pcm_handle, name, SND_PCM_STREAM_CAPTURE, 0); // Blocking mode
    if (err < 0) {
        std::cerr << "ALSACapture: cannot open audio device: " << snd_strerror(err) << std::endl;
        return false;
    }

    snd_pcm_hw_params_t* hw_params = nullptr;
    snd_pcm_hw_params_malloc(&hw_params);
    if (!hw_params) {
        std::cerr << "ALSACapture: cannot allocate hw_params" << std::endl;
        snd_pcm_close(pcm_handle);
        return false;
    }

    err = snd_pcm_hw_params_any(pcm_handle, hw_params);
    if (err < 0) {
        std::cerr << "ALSACapture: cannot initialize hw_params: " << snd_strerror(err) << std::endl;
        snd_pcm_hw_params_free(hw_params);
        snd_pcm_close(pcm_handle);
        return false;
    }

    err = snd_pcm_hw_params_set_access(pcm_handle, hw_params, SND_PCM_ACCESS_RW_INTERLEAVED);
    if (err < 0) {
        std::cerr << "ALSACapture: cannot set access mode: " << snd_strerror(err) << std::endl;
        snd_pcm_hw_params_free(hw_params);
        snd_pcm_close(pcm_handle);
        return false;
    }

    err = snd_pcm_hw_params_set_format(pcm_handle, hw_params, SND_PCM_FORMAT_S16_LE);
    if (err < 0) {
        std::cerr << "ALSACapture: cannot set sample format to S16_LE: " << snd_strerror(err) << std::endl;
        snd_pcm_hw_params_free(hw_params);
        snd_pcm_close(pcm_handle);
        return false;
    }

    unsigned int rate = static_cast<unsigned int>(sampleRate_);
    err = snd_pcm_hw_params_set_rate_near(pcm_handle, hw_params, &rate, nullptr);
    if (err < 0) {
        std::cerr << "ALSACapture: cannot set sample rate: " << snd_strerror(err) << std::endl;
        snd_pcm_hw_params_free(hw_params);
        snd_pcm_close(pcm_handle);
        return false;
    }
    sampleRate_ = static_cast<int>(rate);

    err = snd_pcm_hw_params_set_channels(pcm_handle, hw_params, static_cast<unsigned int>(channels_));
    if (err < 0) {
        std::cerr << "ALSACapture: cannot set channels: " << snd_strerror(err) << std::endl;
        snd_pcm_hw_params_free(hw_params);
        snd_pcm_close(pcm_handle);
        return false;
    }

    err = snd_pcm_hw_params(pcm_handle, hw_params);
    snd_pcm_hw_params_free(hw_params);
    if (err < 0) {
        std::cerr << "ALSACapture: cannot set hw_params: " << snd_strerror(err) << std::endl;
        snd_pcm_close(pcm_handle);
        return false;
    }

    snd_pcm_sw_params_t* sw_params = nullptr;
    snd_pcm_sw_params_malloc(&sw_params);
    if (sw_params) {
        snd_pcm_sw_params_current(pcm_handle, sw_params);
        snd_pcm_sw_params_set_start_threshold(pcm_handle, sw_params, frameSize_);
        snd_pcm_sw_params(pcm_handle, sw_params);
        snd_pcm_sw_params_free(sw_params);
    }

    err = snd_pcm_prepare(pcm_handle);
    if (err < 0) {
        std::cerr << "ALSACapture: cannot prepare device: " << snd_strerror(err) << std::endl;
        snd_pcm_close(pcm_handle);
        return false;
    }

    pcm_ = pcm_handle;
    isDeviceError_ = false;

    // Record the start time
    startTimestamp_ = std::chrono::steady_clock::now();

    return true;
}

void ALSACapture::close() {
    if (pcm_) {
        snd_pcm_drop(pcm_);
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }
}

bool ALSACapture::read(AudioFrame& frame) {
    if (!pcm_) return false;

    int16_t* buffer = new int16_t[static_cast<size_t>(frameSize_) * channels_];
    int err = snd_pcm_readi(pcm_, buffer, frameSize_);

    if (err == -EAGAIN) {
        delete[] buffer;
        return false;
    } else if (err == -EPIPE) {
        err = snd_pcm_recover(pcm_, err, 0);
        if (err < 0) {
            std::cerr << "ALSACapture: error recovering from overrun: " << snd_strerror(err) << std::endl;
            isDeviceError_ = true;
        }
        delete[] buffer;
        return false;
    } else if (err < 0) {
        err = snd_pcm_recover(pcm_, err, 0);
        if (err < 0) {
            std::cerr << "ALSACapture: error recovering from read error: " << snd_strerror(err) << std::endl;
            isDeviceError_ = true;
        }
        delete[] buffer;
        return false;
    } else if (err != frameSize_) {
        std::cerr << "ALSACapture: read " << err << " samples, expected " << frameSize_ << std::endl;
    }

    // Capture monotonic timestamp using steady_clock
    auto currentTimestamp = std::chrono::steady_clock::now();
    auto timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(currentTimestamp - startTimestamp_);

    frame = AudioFrame(buffer, err, channels_, sampleRate_, timestampUs.count());
    delete[] buffer;
    return true;
}

bool ALSACapture::isOpened() const { return pcm_ != nullptr; }

bool ALSACapture::setSampleRate(int sampleRate) {
    if (pcm_) return false;
    sampleRate_ = sampleRate;
    return true;
}

bool ALSACapture::setChannels(int channels) {
    if (pcm_) return false;
    channels_ = channels;
    return true;
}

int ALSACapture::getDeviceCount() {
    int count = 0;
    snd_ctl_t* ctl = nullptr;
    snd_ctl_card_info_t* info = nullptr;
    snd_pcm_info_t* pcminfo = nullptr;

    int card = -1;
    while (snd_card_next(&card) == 0 && card >= 0) {
        char name[128];
        snprintf(name, sizeof(name), "hw:%d", card);
        if (snd_ctl_open(&ctl, name, 0) < 0) continue;
        snd_ctl_card_info_malloc(&info);
        if (snd_ctl_card_info(ctl, info) < 0) {
            snd_ctl_card_info_free(info);
            snd_ctl_close(ctl);
            continue;
        }
        snd_pcm_info_malloc(&pcminfo);
        snd_pcm_info_set_device(pcminfo, 0);
        snd_pcm_info_set_subdevice(pcminfo, 0);
        snd_pcm_info_set_stream(pcminfo, SND_PCM_STREAM_CAPTURE);
        if (snd_ctl_pcm_info(ctl, pcminfo) >= 0) {
            ++count;
        }
        snd_pcm_info_free(pcminfo);
        snd_ctl_card_info_free(info);
        snd_ctl_close(ctl);
    }
    if (count == 0) count = 1;
    return count;
}

bool ALSACapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    (void)index;
    name = "Default ALSA Capture Device";
    path = "default";
    return true;
}

bool ALSACapture::checkDeviceStatus() {
    if (!pcm_) return false;
    return !isDeviceError_;
}
