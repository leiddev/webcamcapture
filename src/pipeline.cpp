#include "pipeline.h"

#include <iostream>
#include <chrono>
#include <thread>
#include <ctime>

VideoPipeline::VideoPipeline()
    : running_(false), captureFpsCounter_(0), convertFpsCounter_(0),
      osdFpsCounter_(0), encodeFpsCounter_(0), streamFpsCounter_(0), encodeDropCounter_(0) {
    lastFpsTime_ = std::chrono::steady_clock::now();
}

VideoPipeline::~VideoPipeline() {
    stop();
}

bool VideoPipeline::start(const Config& config) {
    if (running_) {
        return false;
    }

    config_ = config;

    captureQueue_.setBlocking(false);
    yuvQueue_.setBlocking(false);
    osdQueue_.setBlocking(false);
    h264Queue_.setBlocking(false);

    webcam_ = std::make_unique<WebcamCapture>(WebcamConfig{config.deviceIndex, config.width, config.height, config.pixelFormat, config.fps});
    if (!webcam_->isOpened()) {
        std::cerr << "Failed to open camera" << std::endl;
        return false;
    }

    webcam_->startCapture();

    converter_ = std::unique_ptr<YuvConverter>(new YuvConverter());
    if (!converter_->init(config.width, config.height)) {
        std::cerr << "Failed to initialize YUV converter" << std::endl;
        return false;
    }

    if (config.enableOsd) {
        osdRenderer_ = std::unique_ptr<OsdRenderer>(new OsdRenderer());
        std::string fontPath = config.fontPath;
        if (fontPath.empty()) {
            fontPath = OsdRenderer::getDefaultFontPath();
        }
        if (!osdRenderer_->init(fontPath, config.width, config.height)) {
            std::cerr << "Failed to initialize OSD renderer" << std::endl;
            return false;
        }
        std::cout << "OSD enabled" << std::endl;
    }

    encoder_ = std::unique_ptr<H264Encoder>(new H264Encoder());
    if (!encoder_->init(config.width, config.height, config.fps, config.bitrate)) {
        std::cerr << "Failed to initialize H264 encoder" << std::endl;
        return false;
    }

    rtspServer_ = std::unique_ptr<RtspServer>(new RtspServer());
    if (!rtspServer_->init(config.rtspPort, encoder_->getSPS(), encoder_->getPPS(), config_.width, config_.height, config.bitrate)) {
        std::cerr << "Failed to initialize RTSP server" << std::endl;
        return false;
    }

    rtspServer_->setVideoSource(&h264Queue_);
    rtspServer_->start();

    running_ = true;

    captureThread_ = std::thread(&VideoPipeline::captureLoop, this);
    convertThread_ = std::thread(&VideoPipeline::convertLoop, this);
    if (config.enableOsd) {
        osdThread_ = std::thread(&VideoPipeline::osdLoop, this);
    }
    encodeThread_ = std::thread(&VideoPipeline::encodeLoop, this);

    return true;
}

void VideoPipeline::stop() {
    if (!running_) {
        return;
    }

    running_ = false;

    captureQueue_.setBlocking(false);
    yuvQueue_.setBlocking(false);
    osdQueue_.setBlocking(false);
    h264Queue_.setBlocking(false);

    if (captureThread_.joinable()) captureThread_.join();
    if (convertThread_.joinable()) convertThread_.join();
    if (osdThread_.joinable()) osdThread_.join();
    if (encodeThread_.joinable()) encodeThread_.join();

    if (webcam_) {
        webcam_->stopCapture();
    }

    if (osdRenderer_) {
        osdRenderer_->release();
    }

    rtspServer_->stop();
}

void VideoPipeline::captureLoop() {
    std::cout << "Capture thread started" << std::endl;

    while (running_) {
        WebcamFrame frame = webcam_->read();

        if (frame.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        captureQueue_.push(std::move(frame));
        captureFpsCounter_++;
    }

    std::cout << "Capture thread stopped" << std::endl;
}

void VideoPipeline::convertLoop() {
    std::cout << "Convert thread started" << std::endl;

    while (running_) {
        WebcamFrame frame;

        if (!captureQueue_.pop(frame, 100)) {
            continue;
        }

        std::vector<uint8_t> yuvData(YuvConverter::calculateI420Size(config_.width, config_.height));

        bool success = false;
        if (frame.isJpeg) {
            success = converter_->convertJpegToI420(frame.data, frame.size, yuvData.data());
        } else {
            success = converter_->convertRgbToI420(frame.data, yuvData.data());
        }

        frame.release();

        if (!success) {
            continue;
        }

        if (config_.enableOsd) {
            yuvQueue_.push(std::move(yuvData));
        } else {
            osdQueue_.push(std::move(yuvData));
        }
        convertFpsCounter_++;
    }

    std::cout << "Convert thread stopped" << std::endl;
}

void VideoPipeline::osdLoop() {
    std::cout << "OSD thread started" << std::endl;

    std::string dateFormat = config_.osdTextFormat.empty() ? "%Y-%m-%d %H:%M:%S" : config_.osdTextFormat;

    while (running_) {
        std::vector<uint8_t> yuvData;

        if (!yuvQueue_.pop(yuvData, 100)) {
            continue;
        }

        time_t last = 0;
        time_t now = time(nullptr);
        if (last != now) {
           last = now;
           struct tm* tm_info = localtime(&now);
           char timestamp[64];
           strftime(timestamp, sizeof(timestamp), dateFormat.c_str(), tm_info);

           osdRenderer_->clearTexts();
           osdRenderer_->setText(timestamp, 10, 10, OsdColor::White, config_.fontSize);
           osdRenderer_->render();
        }
        osdRenderer_->overlayToI420(yuvData.data(), config_.width, config_.height);

        osdQueue_.push(std::move(yuvData));
        osdFpsCounter_++;
    }

    std::cout << "OSD thread stopped" << std::endl;
}

void VideoPipeline::encodeLoop() {
    std::cout << "Encode thread started" << std::endl;

    while (running_) {
        std::vector<uint8_t> yuvData;

        if (!osdQueue_.pop(yuvData, 100)) {
            continue;
        }

        auto nals = encoder_->encodeNals(yuvData.data());
        if (nals.empty()) {
            continue;
        }

        for (auto& nal : nals) {
            // Drop the oldest NAL only when the queue is critically full (> 25/60).
            // A small backlog is normal; only discard under sustained back-pressure.
            if (h264Queue_.size() > 25) {
                H264Encoder::EncodedFrame dropped;
                h264Queue_.tryPop(dropped);
                if (dropped.data) {
                    delete[] dropped.data;
                }
                encodeDropCounter_++;
            }

            h264Queue_.tryPush(std::move(nal));
        }
        encodeFpsCounter_++;
    }

    std::cout << "Encode thread stopped" << std::endl;
}

VideoPipeline::Stats VideoPipeline::getStats() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - lastFpsTime_).count();

    Stats stats = {};

    if (elapsed > 0) {
        stats.captureFps = static_cast<int>(captureFpsCounter_.load() / elapsed);
        stats.convertFps = static_cast<int>(convertFpsCounter_.load() / elapsed);
        stats.osdFps = static_cast<int>(osdFpsCounter_.load() / elapsed);
        stats.encodeFps = static_cast<int>(encodeFpsCounter_.load() / elapsed);
        stats.streamFps = static_cast<int>(streamFpsCounter_.load() / elapsed);

        captureFpsCounter_.store(0);
        convertFpsCounter_.store(0);
        osdFpsCounter_.store(0);
        encodeFpsCounter_.store(0);
        streamFpsCounter_.store(0);
        lastFpsTime_ = now;
    }

    stats.captureQueueSize = static_cast<int>(captureQueue_.size());
    stats.yuvQueueSize = static_cast<int>(yuvQueue_.size());
    stats.osdQueueSize = static_cast<int>(osdQueue_.size());
    stats.h264QueueSize = static_cast<int>(h264Queue_.size());
    stats.encodeDrop = static_cast<int>(encodeDropCounter_.exchange(0));

    if (rtspServer_ && rtspServer_->getVideoSource()) {
        auto* src = rtspServer_->getVideoSource();
        stats.streamDelivered = static_cast<int>(src->deliveredCount());
        stats.streamDrop = static_cast<int>(src->dropCount());
    }

    return stats;
}
