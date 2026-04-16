// Windows WaveIn audio capture implementation header
#ifndef WAVEIN_CAPTURE_H
#define WAVEIN_CAPTURE_H

#include <string>
#include <chrono>
#include "audio_capture_interface.h"
#include <windows.h>
#include <mmsystem.h>

class WaveInCapture : public AudioCaptureImpl {
public:
    explicit WaveInCapture(int deviceIndex = -1);

    ~WaveInCapture() override;

    bool open(int deviceIndex = -1) override;
    void close() override;
    bool read(AudioFrame& frame) override;
    bool isOpened() const override;

    bool setSampleRate(int sampleRate) override;
    bool setChannels(int channels) override;

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
    HWAVEIN hwi_;
    WAVEFORMATEX waveFmt_;
    int sampleRate_;
    int channels_;
    int frameSize_;
    int16_t* buffer_;
    size_t bufferSize_;
    std::chrono::steady_clock::time_point startTimestamp_;
};

#endif  // WAVEIN_CAPTURE_H
