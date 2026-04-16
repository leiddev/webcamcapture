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
    , sampleRate_(44100)
    , channels_(1)
    , frameSize_(1024)
    , buffer_(nullptr)
    , bufferSize_(0) {
}

WaveInCapture::~WaveInCapture() { close(); }

bool WaveInCapture::open(int deviceIndex) {
    close();

    waveFmt_.wFormatTag = WAVE_FORMAT_PCM;
    waveFmt_.nChannels = static_cast<WORD>(channels_);
    waveFmt_.nSamplesPerSec = static_cast<DWORD>(sampleRate_);
    waveFmt_.nBlockAlign = static_cast<WORD>(channels_ * sizeof(int16_t));
    waveFmt_.nAvgBytesPerSec = waveFmt_.nSamplesPerSec * waveFmt_.nBlockAlign;
    waveFmt_.wBitsPerSample = 16;
    waveFmt_.cbSize = 0;

    UINT devId = (deviceIndex >= 0) ? static_cast<UINT>(deviceIndex) : WAVE_MAPPER;

    MMRESULT result = waveInOpen(&hwi_, devId, &waveFmt_,
                                 0, 0, CALLBACK_NULL);
    if (result != MMSYSERR_NOERROR) {
        std::cerr << "WaveInCapture: waveInOpen failed, err=" << result << std::endl;
        hwi_ = nullptr;
        return false;
    }

    bufferSize_ = frameSize_ * channels_ * sizeof(int16_t);
    buffer_ = new int16_t[bufferSize_ / sizeof(int16_t)];

    result = waveInStart(hwi_);
    if (result != MMSYSERR_NOERROR) {
        std::cerr << "WaveInCapture: waveInStart failed, err=" << result << std::endl;
        delete[] buffer_;
        buffer_ = nullptr;
        waveInClose(hwi_);
        hwi_ = nullptr;
        return false;
    }

    // Record the start time
    startTimestamp_ = std::chrono::steady_clock::now();

    return true;
}

void WaveInCapture::close() {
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

bool WaveInCapture::read(AudioFrame& frame) {
    if (!hwi_ || !buffer_) return false;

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

    int samples = static_cast<int>(hdr.dwBytesRecorded) / (channels_ * sizeof(int16_t));
    int16_t* data = new int16_t[samples * channels_];
    memcpy(data, buffer_, hdr.dwBytesRecorded);

    // Capture monotonic timestamp using steady_clock
    auto currentTimestamp = std::chrono::steady_clock::now();
    auto timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(currentTimestamp - startTimestamp_);

    frame = AudioFrame(data, samples, channels_, sampleRate_, timestampUs.count());
    delete[] data;
    return true;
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