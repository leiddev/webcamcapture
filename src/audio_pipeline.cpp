// Audio pipeline coordinator implementation
#include "audio_pipeline.h"
#include "aac_encoder.h"
#include <iostream>
#include <chrono>
#include <ctime>
#include <cstring>

AudioPipeline::AudioPipeline()
    : running_(false), sampleRate_(16000) {
    lastFpsTime_ = std::chrono::steady_clock::now();
}

AudioPipeline::~AudioPipeline() {
    stop();
}

bool AudioPipeline::start(const AudioPipelineConfig& config) {
    if (running_) {
        return false;
    }

    config_ = config;
    sampleRate_ = config.sampleRate;

    captureQueue_.setBlocking(true);
    aacQueue_.setBlocking(true);
    audioRecordQueue_.setBlocking(true);

    // Create audio capture
    capture_ = std::make_unique<AudioCapture>(config.deviceIndex);

    // Configure sample rate and channels before opening
    if (!capture_->setSampleRate(config.sampleRate)) {
        std::cerr << "AudioPipeline: failed to set sample rate" << std::endl;
        return false;
    }
    if (!capture_->setChannels(config.channels)) {
        std::cerr << "AudioPipeline: failed to set channels" << std::endl;
        return false;
    }

    if (!capture_->open(config.deviceIndex)) {
        std::cerr << "AudioPipeline: failed to open audio capture" << std::endl;
        return false;
    }

    std::cout << "Audio capture opened: " << config.sampleRate << "Hz, "
              << config.channels << " channel(s), device " << ((config.deviceIndex == -1) ? "auto" : std::to_string(config.deviceIndex)) << std::endl;

    // Create AAC encoder using the factory function
    encoder_ = createAACEncoder();
    if (!encoder_->init(config.sampleRate, config.channels, config.bitrate)) {
        std::cerr << "AudioPipeline: failed to initialize AAC encoder" << std::endl;
        return false;
    }

    std::cout << "AAC encoder initialized: " << config.bitrate << " bps" << std::endl;

    running_ = true;
    captureThread_ = std::thread(&AudioPipeline::audioCaptureLoop, this);
    encodeThread_ = std::thread(&AudioPipeline::audioEncodeLoop, this);
    if (writer_) {
        recordThread_ = std::thread(&AudioPipeline::audioRecordLoop_, this);
    }

    return true;
}

void AudioPipeline::stop() {
    if (!running_) {
        return;
    }

    running_ = false;

    captureQueue_.setBlocking(false);
    aacQueue_.setBlocking(false);
    audioRecordQueue_.setBlocking(false);

    if (captureThread_.joinable()) captureThread_.join();
    if (encodeThread_.joinable()) encodeThread_.join();
    if (recordThread_.joinable()) recordThread_.join();

    if (capture_) {
        capture_->close();
    }
    if (encoder_) {
        encoder_->close();
    }
}

void AudioPipeline::audioCaptureLoop() {
    std::cout << "Audio capture thread started" << std::endl;

    std::chrono::steady_clock::time_point lastFrameTime_ = std::chrono::steady_clock::now();
    int streamTimeoutMs_ = 3000; // 3 seconds without frames indicates stream loss
    int consecutiveEmptyCount_ = 0;

    while (running_) {
        AudioFrame frame;

        capture_->read(frame);

        if (!frame.empty()) {
            consecutiveEmptyCount_ = 0;
            lastFrameTime_ = std::chrono::steady_clock::now();
            captureQueue_.tryPush(std::move(frame));
            fpsCounters_[0]++;  // Capture counter
        } else {
            // No frame - perform timeout and device exception detection
            consecutiveEmptyCount_++;
            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFrameTime_).count();

            if (elapsed > streamTimeoutMs_) {
                std::cerr << "Audio stream timeout: no frames for " << elapsed << "ms" << std::endl;
                break;
            }
            if (!capture_->checkDeviceStatus()) {
                std::cerr << "Audio capture device lost!" << std::endl;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    std::cout << "Audio capture thread stopped" << std::endl;
}

void AudioPipeline::audioEncodeLoop() {
    std::cout << "Audio encode thread started" << std::endl;

    while (running_) {
        AudioFrame frame;

        if (!captureQueue_.pop(frame, kPopTimeoutMs)) {
            continue;
        }

        if (frame.empty()) {
            continue;
        }

        // Encode the audio frame
        EncodedFrame aacFrame = encoder_->encode(frame.data, frame.samples * frame.channels, frame.timestampUs);

        if (!aacFrame.empty()) {
            // Drop if queue is critically full
            while (aacQueue_.size() > 25) {
                EncodedFrame dropped;
                aacQueue_.tryPop(dropped);
            }
            // Push to both queues - push a copy to audioRecordQueue_ first, then move to aacQueue_
            audioRecordQueue_.tryPush(EncodedFrame(aacFrame));
            aacQueue_.tryPush(std::move(aacFrame));
            fpsCounters_[1]++;  // Encode counter
        }
    }

    std::cout << "Audio encode thread stopped" << std::endl;
}

AudioPipelineStats AudioPipeline::getStats() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - lastFpsTime_).count();

    AudioPipelineStats stats = {};

    if (elapsed > 0) {
        stats.captureFps = static_cast<int>(fpsCounters_[0].load() / elapsed);
        stats.encodeFps  = static_cast<int>(fpsCounters_[1].load() / elapsed);

        fpsCounters_[0].store(0);
        fpsCounters_[1].store(0);
        lastFpsTime_ = now;
    }

    stats.queueSize = static_cast<int>(aacQueue_.size());

    return stats;
}

void AudioPipeline::attachWriter(VideoWriter* writer) {
    writer_ = writer;
    if (running_ && writer && !recordThread_.joinable()) {
        recordThread_ = std::thread(&AudioPipeline::audioRecordLoop_, this);
    }
}

void AudioPipeline::detachWriter() {
    if (recordThread_.joinable()) {
        recordThread_.join();
    }
    writer_ = nullptr;
}

void AudioPipeline::audioRecordLoop_() {
    std::cout << "Audio record thread started" << std::endl;

    while (running_) {
        EncodedFrame frame;
        if (!audioRecordQueue_.pop(frame, kPopTimeoutMs)) {
            continue;
        }
        if (writer_ && writer_->isRecording()) {
            if (writer_->writeAudioFrame(frame) < 0) {
                std::cerr << "Warning: Failed to write audio frame" << std::endl;
                break;
            }
        }
    }

    std::cout << "Audio record thread stopped" << std::endl;
}
