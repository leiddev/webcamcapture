// Linux ALSA audio capture implementation header
#ifndef ALSA_CAPTURE_H
#define ALSA_CAPTURE_H

#include <string>
#include <chrono>
#include "audio_capture_interface.h"
#include <alsa/asoundlib.h>

class ALSACapture : public AudioCaptureImpl {
public:
    explicit ALSACapture(int deviceIndex = -1);

    ~ALSACapture() override;

    bool open(int deviceIndex = -1) override;
    void close() override;
    bool read(AudioFrame& frame) override;
    bool isOpened() const override;

    bool setSampleRate(int sampleRate) override;
    bool setChannels(int channels) override;

    static int getDeviceCount();
    static bool getDeviceInfo(int index, std::string& name, std::string& path);

    bool checkDeviceStatus() override;

private:
    snd_pcm_t* pcm_;
    int sampleRate_;
    int channels_;
    int frameSize_;  // samples per channel per read
    std::chrono::steady_clock::time_point startTimestamp_;
    bool isDeviceError_;
};

#endif  // ALSA_CAPTURE_H
