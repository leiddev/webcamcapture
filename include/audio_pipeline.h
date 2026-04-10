// Audio pipeline coordinator
// Manages audio capture and AAC encoding threads
#ifndef AUDIO_PIPELINE_H
#define AUDIO_PIPELINE_H

#include <thread>
#include <atomic>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <vector>
#include <array>

#include "audio_capture_interface.h"
#include "aac_encoder.h"
#include "frame_queue.h"

using AACFrameQueue = FrameQueue<AACFrame>;

struct AudioPipelineConfig {
    bool enable = false;
    int deviceIndex = 0;
    int sampleRate = 44100;
    int channels = 1;      // 1=mono, 2=stereo
    int bitrate = 128000;
};

struct AudioPipelineStats {
    int captureFps = 0;
    int encodeFps = 0;
    int queueSize = 0;
};

class AudioPipeline {
public:
    AudioPipeline();
    ~AudioPipeline();

    bool start(const AudioPipelineConfig& config);
    void stop();

    bool isRunning() const { return running_; }
    AudioPipelineStats getStats();

    AACFrameQueue* getAacQueue() { return &aacQueue_; }
    AACFrameQueue* getRecordAacQueue() { return &audioRecordQueue_; }
    AACEncoder* getEncoder() { return encoder_.get(); }
    int getSampleRate() const { return sampleRate_; }

private:
    void audioCaptureLoop();
    void audioEncodeLoop();

    std::unique_ptr<AudioCapture> capture_;
    std::unique_ptr<AACEncoder> encoder_;

    // Factory to create the concrete AAC encoder
    std::unique_ptr<AACEncoder> createEncoder();

    FrameQueue<AudioFrame> captureQueue_{5};
    AACFrameQueue aacQueue_{30};
    AACFrameQueue audioRecordQueue_{30};

    std::thread captureThread_;
    std::thread encodeThread_;

    std::atomic<bool> running_;

    AudioPipelineConfig config_;
    int sampleRate_;

    std::array<std::atomic<int>, 2> fpsCounters_{};  // 0=Capture, 1=Encode
    std::chrono::steady_clock::time_point lastFpsTime_;

    static constexpr int kPopTimeoutMs = 100;
};

#endif  // AUDIO_PIPELINE_H
