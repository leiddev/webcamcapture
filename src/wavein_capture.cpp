// Windows WaveIn audio capture implementation
#include "audio_capture_interface.h"
#include "wavein_capture.h"
#include <windows.h>
#include <mmsystem.h>
#include <iostream>
#include <cstring>

#pragma comment(lib, "winmm.lib")

WaveInCapture::WaveInCapture(int deviceIndex)
    : AudioCaptureImpl(deviceIndex)
    , hwi_(nullptr)
    , sampleRate_(16000)
    , channels_(1)
    , frameSize_(1024) {
}

WaveInCapture::~WaveInCapture() { close(); }

// static
DWORD WINAPI WaveInCapture::WaveInCallbackStatic(HANDLE h, UINT msg, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2) {
    auto* self = reinterpret_cast<WaveInCapture*>(instance);
    return self->WaveInCallback(h, msg, p1, p2);
}

DWORD WaveInCapture::WaveInCallback(HANDLE h, UINT msg, DWORD_PTR p1, DWORD_PTR p2) {
    (void)h; (void)p2;
    if (!running_)
        return 0;

    switch (msg) {
    case WIM_DATA: {
        auto* hdr = reinterpret_cast<WAVEHDR*>(p1);
        if (hdr->lpData && hdr->dwBytesRecorded > 0) {
            int samples = hdr->dwBytesRecorded / (channels_ * sizeof(int16_t));
            auto ts = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTimestamp_);
            AudioFrame f(reinterpret_cast<int16_t*>(hdr->lpData), samples, channels_, sampleRate_, ts.count());
            frameQueue_->tryPush(std::move(f));
        }
        // Immediately recycle buffer - prepare was done once at open()
        hdr->dwBytesRecorded = 0;
        hdr->dwFlags = 0;
        waveInPrepareHeader(hwi_, hdr, sizeof(WAVEHDR));
        waveInAddBuffer(hwi_, hdr, sizeof(WAVEHDR));
        break;
    }
    case WIM_OPEN:
        std::cout << "WaveInCapture: open" << std::endl;
        break;
    case WIM_CLOSE:
        std::cout << "WaveInCapture: close" << std::endl;
        break;
    }
    return 0;
}

bool WaveInCapture::open(int deviceIndex) {
    close();

    waveFmt_.wFormatTag = WAVE_FORMAT_PCM;
    waveFmt_.nChannels = static_cast<WORD>(channels_);
    waveFmt_.nSamplesPerSec = static_cast<DWORD>(sampleRate_);
    waveFmt_.nBlockAlign = static_cast<WORD>(channels_ * sizeof(int16_t));
    waveFmt_.nAvgBytesPerSec = waveFmt_.nSamplesPerSec * waveFmt_.nBlockAlign;
    waveFmt_.wBitsPerSample = 16;
    waveFmt_.cbSize = 0;

    frameQueue_ = std::make_unique<FrameQueue<AudioFrame>>(NUM_BUFFERS * 2);
    running_ = true;
    deviceIndex_ = deviceIndex;

    UINT devId = (deviceIndex >= 0) ? static_cast<UINT>(deviceIndex) : WAVE_MAPPER;

    MMRESULT result = waveInOpen(&hwi_, devId, &waveFmt_,
                                 reinterpret_cast<DWORD_PTR>(&WaveInCallbackStatic),
                                 reinterpret_cast<DWORD_PTR>(this),
                                 CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR) {
        std::string msg;
        switch (result) {
            case MMSYSERR_ALLOCATED: msg = "device already allocated"; break;
            case MMSYSERR_BADDEVICEID: msg = "device ID out of range"; break;
            case MMSYSERR_NODRIVER: msg = "no device driver present"; break;
            case MMSYSERR_NOMEM: msg = "memory allocation error"; break;
            case WAVERR_BADFORMAT: msg = "unsupported wave format"; break;
            default: msg = "unknow err";  break;
        }
        std::cerr << "WaveInCapture: waveInOpen failed, err=" << std::to_string(result) << ", msg: " << msg << std::endl;
        close();
        return false;
    }

    int bufferSize = frameSize_ * channels_ * sizeof(int16_t);
    buffers_.resize(NUM_BUFFERS);
    headers_.resize(NUM_BUFFERS);
    for (int i = 0; i < NUM_BUFFERS; ++i) {
        buffers_[i] = new int16_t[bufferSize / sizeof(int16_t)];
        headers_[i] = {};
        headers_[i].lpData = reinterpret_cast<LPSTR>(buffers_[i]);
        headers_[i].dwBufferLength = static_cast<DWORD>(bufferSize);

        MMRESULT r = waveInPrepareHeader(hwi_, &headers_[i], sizeof(WAVEHDR));
        if (r != MMSYSERR_NOERROR) {
            std::cerr << "WaveInCapture: waveInPrepareHeader failed, i=" << i << ", err=" << r << std::endl;
            close();
            return false;
        }

        r = waveInAddBuffer(hwi_, &headers_[i], sizeof(WAVEHDR));
        if (r != MMSYSERR_NOERROR) {
            std::cerr << "WaveInCapture: waveInAddBuffer failed, i=" << i << ", err=" << r << std::endl;
            close();
            return false;
        }
    }

    startTimestamp_ = std::chrono::steady_clock::now();
    result = waveInStart(hwi_);
    if (result != MMSYSERR_NOERROR) {
        std::cerr << "WaveInCapture: waveInStart failed, err=" << result << std::endl;
        close();
        return false;
    }

    return true;
}

void WaveInCapture::close() {
    running_ = false;

    if (hwi_) {
        waveInStop(hwi_);
        waveInReset(hwi_);
        for (int i = 0; i < NUM_BUFFERS && i < static_cast<int>(headers_.size()); ++i) {
            waveInUnprepareHeader(hwi_, &headers_[i], sizeof(WAVEHDR));
        }
        waveInClose(hwi_);
        hwi_ = nullptr;
    }
    for (int i = 0; i < static_cast<int>(buffers_.size()); ++i) {
        delete[] buffers_[i];
    }
    buffers_.clear();
    headers_.clear();
    frameQueue_.reset();
}

bool WaveInCapture::read(AudioFrame& frame) {
    if (!hwi_ || !frameQueue_) return false;
    return frameQueue_->tryPop(frame);
}

bool WaveInCapture::isOpened() const { return hwi_ != nullptr; }

bool WaveInCapture::setSampleRate(int sampleRate) {
    if (hwi_) return false;
    sampleRate_ = sampleRate;
    return true;
}

bool WaveInCapture::setChannels(int channels) {
    if (hwi_) return false;
    channels_ = channels;
    return true;
}

int WaveInCapture::getDeviceCount() {
    return static_cast<int>(waveInGetNumDevs());
}

bool WaveInCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    UINT devId = (index >= 0) ? static_cast<UINT>(index) : WAVE_MAPPER;
    WAVEINCAPS caps;
    MMRESULT r = waveInGetDevCaps(devId, &caps, sizeof(caps));
    if (r != MMSYSERR_NOERROR) {
        name = "Unknown";
        path = "";
        return false;
    }
    name = caps.szPname;
    path = std::to_string(devId);
    return true;
}

bool WaveInCapture::checkDeviceStatus() {
    if (!hwi_) return false;
    return true;
}
