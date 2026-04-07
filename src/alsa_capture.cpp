// Linux ALSA audio capture implementation
#include "audio_capture.h"
#include <iostream>
#include <alsa/asoundlib.h>

class ALSACapture : public AudioCaptureImpl {
public:
    explicit ALSACapture(int deviceIndex = 0) : AudioCaptureImpl(deviceIndex), pcm_(nullptr), sampleRate_(44100), channels_(1), frameSize_(1024) {}

    ~ALSACapture() override { close(); }

    bool open(int deviceIndex = 0) override {
        (void)deviceIndex;
        close();

        int err;
        snd_pcm_t* pcm_handle = nullptr;

        // Open the default capture device
        err = snd_pcm_open(&pcm_handle, "default", SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK);
        if (err < 0) {
            std::cerr << "ALSACapture: cannot open audio device: " << snd_strerror(err) << std::endl;
            return false;
        }

        // Set hardware parameters: S16_LE interleaved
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

        // Set software parameters for low latency
        snd_pcm_sw_params_t* sw_params = nullptr;
        snd_pcm_sw_params_malloc(&sw_params);
        if (sw_params) {
            snd_pcm_sw_params_current(pcm_handle, sw_params);
            snd_pcm_sw_params_set_start_threshold(pcm_handle, sw_params, frameSize_);
            snd_pcm_sw_params(pcm_handle, sw_params);
            snd_pcm_sw_params_free(sw_params);
        }

        // Prepare the device
        err = snd_pcm_prepare(pcm_handle);
        if (err < 0) {
            std::cerr << "ALSACapture: cannot prepare device: " << snd_strerror(err) << std::endl;
            snd_pcm_close(pcm_handle);
            return false;
        }

        pcm_ = pcm_handle;
        return true;
    }

    void close() override {
        if (pcm_) {
            snd_pcm_drop(pcm_);
            snd_pcm_close(pcm_);
            pcm_ = nullptr;
        }
    }

    bool read(AudioFrame& frame) override {
        if (!pcm_) return false;

        // Interleaved S16: frameSize_ samples per channel
        int16_t* buffer = new int16_t[static_cast<size_t>(frameSize_) * channels_];
        int err = snd_pcm_readi(pcm_, buffer, frameSize_);

        if (err == -EAGAIN) {
            // No data available yet (non-blocking mode), return empty frame
            delete[] buffer;
            frame.release();
            return false;
        } else if (err == -EPIPE) {
            // Overrun, recover
            snd_pcm_prepare(pcm_);
            delete[] buffer;
            frame.release();
            return false;
        } else if (err < 0) {
            std::cerr << "ALSACapture: read error: " << snd_strerror(err) << std::endl;
            delete[] buffer;
            frame.release();
            return false;
        } else if (err != frameSize_) {
            // Partial read, still use what we got
        }

        int64_t timestampUs = 0;
        frame = AudioFrame(buffer, err, channels_, sampleRate_, timestampUs);
        // AudioFrame copies the data, so delete our temp buffer
        delete[] buffer;
        return true;
    }

    bool isOpened() const override { return pcm_ != nullptr; }

    bool setSampleRate(int sampleRate) override {
        if (pcm_) return false;  // Cannot change while open
        sampleRate_ = sampleRate;
        return true;
    }

    bool setChannels(int channels) override {
        if (pcm_) return false;  // Cannot change while open
        channels_ = channels;
        return true;
    }

    static int getDeviceCount() {
        // Count available capture devices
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
        // Ensure at least 1 (the default device)
        if (count == 0) count = 1;
        return count;
    }

    static bool getDeviceInfo(int index, std::string& name, std::string& path) {
        (void)index;
        (void)name;
        (void)path;
        // Simplified: just return the default device
        name = "Default ALSA Capture Device";
        path = "default";
        return true;
    }

private:
    snd_pcm_t* pcm_;
    int sampleRate_;
    int channels_;
    int frameSize_;  // samples per channel per read
};

// AudioCapture facade implementation
AudioCapture::AudioCapture(int deviceIndex) {
    (void)deviceIndex;
#ifdef __linux__
    impl_.reset(new ALSACapture(deviceIndex));
#else
    impl_.reset(nullptr);  // Windows uses DS audio capture
#endif
}

AudioCapture::~AudioCapture() {}

bool AudioCapture::open(int deviceIndex) {
    if (!impl_) return false;
    return impl_->open(deviceIndex);
}

void AudioCapture::close() {
    if (impl_) impl_->close();
}

bool AudioCapture::read(AudioFrame& frame) {
    if (!impl_) return false;
    return impl_->read(frame);
}

bool AudioCapture::isOpened() const {
    return impl_ && impl_->isOpened();
}

bool AudioCapture::setSampleRate(int sampleRate) {
    if (!impl_) return false;
    return impl_->setSampleRate(sampleRate);
}

bool AudioCapture::setChannels(int channels) {
    if (!impl_) return false;
    return impl_->setChannels(channels);
}

int AudioCapture::getDeviceCount() {
#ifdef __linux__
    return ALSACapture::getDeviceCount();
#else
    return 0;
#endif
}

bool AudioCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
#ifdef __linux__
    return ALSACapture::getDeviceInfo(index, name, path);
#else
    (void)index;
    (void)name;
    (void)path;
    return false;
#endif
}
