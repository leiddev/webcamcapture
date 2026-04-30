// Virtual audio test-wave generator: produces a continuous PCM sine tone
#ifndef TEST_WAVE_CAPTURE_H
#define TEST_WAVE_CAPTURE_H

#include "audio_capture_interface.h"
#include <chrono>

class TestWaveCapture : public AudioCaptureImpl {
public:
    explicit TestWaveCapture(const AudioCaptureConfig& config);
    ~TestWaveCapture() override;

    bool open(int deviceIndex = -1) override;
    void close() override;
    bool read(AudioFrame& frame) override;
    bool isOpened() const override;

private:
    int sampleRate_;
    int channels_;
    int frameSize_;
    bool opened_;

    double phase_;
    std::chrono::steady_clock::time_point lastFrameTime_;
    std::chrono::steady_clock::time_point startTimestamp_;
    bool firstFrame_;
};

#endif  // TEST_WAVE_CAPTURE_H
