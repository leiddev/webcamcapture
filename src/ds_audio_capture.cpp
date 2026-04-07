// Windows WaveIn audio capture implementation
// Uses waveIn* API (MME) for broad compatibility without DirectShow complexity.
#include "audio_capture.h"
#include <windows.h>
#include <mmsystem.h>
#include <iostream>
#include <cstring>

#pragma comment(lib, "winmm.lib")

class WaveInCapture : public AudioCaptureImpl {
public:
    explicit WaveInCapture(int deviceIndex = 0)
        : AudioCaptureImpl(deviceIndex)
        , hwi_(nullptr)
        , sampleRate_(44100)
        , channels_(1)
        , frameSize_(1024)
        , buffer_(nullptr)
        , bufferSize_(0) {
    }

    ~WaveInCapture() override { close(); }

    bool open(int /*deviceIndex*/) override {
        close();

        // Set format: PCM 16-bit interleaved before opening
        waveFmt_.wFormatTag = WAVE_FORMAT_PCM;
        waveFmt_.nChannels = static_cast<WORD>(channels_);
        waveFmt_.nSamplesPerSec = static_cast<DWORD>(sampleRate_);
        waveFmt_.nBlockAlign = static_cast<WORD>(channels_ * sizeof(int16_t));
        waveFmt_.nAvgBytesPerSec = waveFmt_.nSamplesPerSec * waveFmt_.nBlockAlign;
        waveFmt_.wBitsPerSample = 16;
        waveFmt_.cbSize = 0;

        // Open the waveform input device (WAVE_MAPPER selects default)
        MMRESULT result = waveInOpen(&hwi_, WAVE_MAPPER, &waveFmt_,
                                     0, 0, CALLBACK_NULL);
        if (result != MMSYSERR_NOERROR) {
            std::cerr << "WaveInCapture: waveInOpen failed, err=" << result << std::endl;
            hwi_ = nullptr;
            return false;
        }

        // Allocate a single buffer large enough for one audio chunk
        bufferSize_ = frameSize_ * channels_ * sizeof(int16_t);
        buffer_ = new int16_t[bufferSize_ / sizeof(int16_t)];

        // Start recording
        result = waveInStart(hwi_);
        if (result != MMSYSERR_NOERROR) {
            std::cerr << "WaveInCapture: waveInStart failed, err=" << result << std::endl;
            delete[] buffer_;
            buffer_ = nullptr;
            waveInClose(hwi_);
            hwi_ = nullptr;
            return false;
        }

        return true;
    }

    void close() override {
        if (hwi_) {
            waveInReset(hwi_);
            waveInClose(hwi_);
            hwi_ = nullptr;
        }
        if (buffer_) {
            delete[] buffer_;
            buffer_ = nullptr;
        }
    }

    bool read(AudioFrame& frame) override {
        if (!hwi_ || !buffer_) return false;

        // Submit the buffer to the device
        WAVEHDR hdr = {};
        hdr.lpData = reinterpret_cast<LPSTR>(buffer_);
        hdr.dwBufferLength = static_cast<DWORD>(bufferSize_);

        MMRESULT result = waveInPrepareHeader(hwi_, &hdr, sizeof(WAVEHDR));
        if (result != MMSYSERR_NOERROR) {
            return false;
        }

        result = waveInAddBuffer(hwi_, &hdr, sizeof(WAVEHDR));
        if (result != MMSYSERR_NOERROR) {
            waveInUnprepareHeader(hwi_, &hdr, sizeof(WAVEHDR));
            return false;
        }

        // Wait for the buffer to be filled (polling loop)
        int waitCount = 0;
        while (!(hdr.dwFlags & WHDR_DONE) && waitCount < 50) {
            Sleep(1);
            ++waitCount;
        }

        waveInUnprepareHeader(hwi_, &hdr, sizeof(WAVEHDR));

        if (!(hdr.dwFlags & WHDR_DONE)) {
            return false;
        }

        if (hdr.dwBytesRecorded == 0) {
            return false;
        }

        // Copy the data into an AudioFrame
        int samples = static_cast<int>(hdr.dwBytesRecorded) / (channels_ * sizeof(int16_t));
        int16_t* data = new int16_t[samples * channels_];
        memcpy(data, buffer_, hdr.dwBytesRecorded);

        int64_t timestampUs = 0;
        frame = AudioFrame(data, samples, channels_, sampleRate_, timestampUs);
        delete[] data;
        return true;
    }

    bool isOpened() const override { return hwi_ != nullptr; }

    bool setSampleRate(int sampleRate) override {
        if (hwi_) return false;
        sampleRate_ = sampleRate;
        return true;
    }

    bool setChannels(int channels) override {
        if (hwi_) return false;
        channels_ = channels;
        return true;
    }

    static int getDeviceCount() {
        return static_cast<int>(waveInGetNumDevs());
    }

    static bool getDeviceInfo(int index, std::string& name, std::string& path) {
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

private:
    HWAVEIN hwi_;
    WAVEFORMATEX waveFmt_;  // Use WAVEFORMATEX for format, not WAVEINCAPS
    int sampleRate_;
    int channels_;
    int frameSize_;
    int16_t* buffer_;
    size_t bufferSize_;
};

// AudioCapture facade implementation for Windows
AudioCapture::AudioCapture(int deviceIndex) {
    (void)deviceIndex;
#ifdef _WIN32
    impl_.reset(new WaveInCapture(deviceIndex));
#else
    impl_.reset(nullptr);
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
#ifdef _WIN32
    return WaveInCapture::getDeviceCount();
#else
    return 0;
#endif
}

bool AudioCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
#ifdef _WIN32
    return WaveInCapture::getDeviceInfo(index, name, path);
#else
    (void)index;
    (void)name;
    (void)path;
    return false;
#endif
}
