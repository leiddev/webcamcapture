// Audio pipeline coordinator
// Manages audio capture and AAC encoding threads
#ifndef AUDIO_PIPELINE_H
#define AUDIO_PIPELINE_H

#include <thread>
#include <atomic>
#include <memory>
#include <condition_variable>
#include <vector>
#include <array>

#include "audio_capture_interface.h"
#include "aac_encoder.h"
#include "frame_queue.h"
#include "video_writer.h"

using AACFrameQueue = FrameQueue<EncodedFrame>;

struct AudioPipelineConfig {
    bool enable = false;
    AudioCaptureBackend backend = AudioCaptureBackend::AUTO;
    int deviceIndex = -1;  // -1 for auto
    int sampleRate = 16000;
    int channels = 1;      // 1=mono, 2=stereo
    int frameSize = 1024;  // 1024 samples to be read per channel every time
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
    AACEncoder* getEncoder() { return encoder_.get(); }
    int getSampleRate() const { return sampleRate_; }

    void attachWriter(VideoWriter* writer);
    void detachWriter();

private:
    void audioCaptureLoop();
    void audioEncodeLoop();
    void audioRecordLoop_();

    std::unique_ptr<AudioCapture> capture_;
    std::unique_ptr<AACEncoder> encoder_;

    FrameQueue<AudioFrame> captureQueue_{30};
    AACFrameQueue aacQueue_{30};
    AACFrameQueue audioRecordQueue_{30};

    std::thread captureThread_;
    std::thread encodeThread_;
    std::thread recordThread_;

    std::atomic<bool> running_;

    AudioPipelineConfig config_;
    int sampleRate_;

    std::array<std::atomic<int>, 2> fpsCounters_{};
    std::chrono::steady_clock::time_point lastFpsTime_;

    VideoWriter* writer_ = nullptr;

    static constexpr int kPopTimeoutMs = 100;
};

#endif  // AUDIO_PIPELINE_H
