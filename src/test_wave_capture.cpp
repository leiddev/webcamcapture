/**
 * @file test_wave_capture.cpp
 * @brief Virtual audio source that generates a continuous sine wave.
 *
 * Used for testing the audio pipeline (encoding, RTSP streaming, recording)
 * without requiring a physical microphone. The generated signal is fully
 * deterministic and sample-accurate, making it ideal for reproducible testing.
 */

#include "test_wave_capture.h"
#include "audio_frame.h"
#include <cmath>
#include <chrono>
#include <thread>

/* 500 Hz yields a clean phase wrap every 32 samples at 16 kHz
 * (16 000 / 500 = 32), so the per-frame sine pattern repeats exactly
 * with no accumulated rounding error. Amplitude is ~50% of full scale
 * to leave PCM headroom and avoid clipping downstream. */
static constexpr int kDefaultFrequency = 500;  // Hz
static constexpr int16_t kAmplitude = 16000;    // PCM peak (~50% of INT16_MAX)

TestWaveCapture::TestWaveCapture(const AudioCaptureConfig& config)
    : AudioCaptureImpl(config)
    , sampleRate_(config.sampleRate)
    , channels_(config.channels)
    , frameSize_(config.frameSize)
    , opened_(false)
    , phase_(0.0)
    , firstFrame_(true)
    , startTimestamp_(std::chrono::steady_clock::now()) {
}

/* Delegating to close() keeps the reset logic in one place. */
TestWaveCapture::~TestWaveCapture() { close(); }

bool TestWaveCapture::open(int deviceIndex) {
    (void)deviceIndex;
    if (opened_) return true;
    lastFrameTime_ = std::chrono::steady_clock::now();
    opened_ = true;
    return true;
}

void TestWaveCapture::close() {
    opened_ = false;
    phase_ = 0.0;
    firstFrame_ = true;  // reserved for future use (e.g., PTS initialisation)
    startTimestamp_ = std::chrono::steady_clock::time_point{};
}

bool TestWaveCapture::read(AudioFrame& frame) {
    if (!opened_) return false;

    /* Wait until the real-time deadline for this frame arrives. The 0.7×
     * sleep + spin loop pattern reduces CPU waste under light load while
     * still meeting timing with coarse system schedulers (resolution ~1 ms). */
    auto interval = std::chrono::milliseconds(1000 * frameSize_ / sampleRate_);
    auto now = std::chrono::steady_clock::now();
    auto targetTime = lastFrameTime_ + interval;
    auto remaining = targetTime - now;

    if (remaining > std::chrono::milliseconds(2)) {
        std::this_thread::sleep_for(remaining * 0.7);
    }
    while (std::chrono::steady_clock::now() < targetTime) {
        std::this_thread::yield();
    }
    lastFrameTime_ = std::chrono::steady_clock::now();

    int totalSamples = frameSize_ * channels_;
    int16_t* buffer = new int16_t[totalSamples];

    /* phaseStep: radians per sample.  phase_ accumulates and wraps modulo 2π
     * so sin() always receives a normalised input and no floating-point
     * overflow can occur even after hours of continuous generation. */
    double phaseStep = 2.0 * std::acos(-1.0) * kDefaultFrequency / sampleRate_;
    for (int i = 0; i < frameSize_; ++i) {
        int16_t sample = static_cast<int16_t>(kAmplitude * std::sin(phase_));
        phase_ += phaseStep;
        for (int ch = 0; ch < channels_; ++ch) {
            buffer[i * channels_ + ch] = sample;
        }
    }
    if (phase_ >= 2.0 * std::acos(-1.0)) {
        phase_ -= 2.0 * std::acos(-1.0);
    }

    auto ts = std::chrono::duration_cast<std::chrono::microseconds>(
        lastFrameTime_ - startTimestamp_);
    frame = AudioFrame(buffer, frameSize_, channels_, sampleRate_, ts.count());
    delete[] buffer;
    return true;
}

bool TestWaveCapture::isOpened() const { return opened_; }
