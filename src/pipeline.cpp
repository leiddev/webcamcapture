#include "pipeline.h"
#include "face_detector.h"

#include <iostream>
#include <chrono>
#include <thread>
#include <ctime>
#include <mutex>
#include <cstring>

VideoPipeline::VideoPipeline()
    : running_(false) {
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

    captureQueue_.setBlocking(true);
    convertQueue_.setBlocking(true);
    detectQueue_.setBlocking(true);
    osdQueue_.setBlocking(true);
    h264Queue_.setBlocking(true);
    recordQueue_.setBlocking(true);

    if (!initCapture()) {
        return false;
    }
    if (!initConverter()) {
        return false;
    }
    if (config.enableDetect) {
        if (!initDetect()) {
            return false;
        }
    }
    if (config.enableOsd) {
        if (!initOsd()) {
            return false;
        }
    }
    if (!initEncoder()) {
        return false;
    }

    // Audio pipeline must start BEFORE RTSP server (so we have ASC for SDP)
    if (config.audio.enable) {
        audioPipeline_ = std::make_unique<AudioPipeline>();
        if (!audioPipeline_->start(config.audio)) {
            std::cerr << "Warning: Failed to start audio pipeline, continuing without audio" << std::endl;
            audioPipeline_.reset();
        }
    }

    if (!initStream()) {
        return false;
    }

    if (config_.enableRecord) {
        initRecord();
    }

    running_ = true;
    startThreads();

    return true;
}

bool VideoPipeline::initCapture() {
    webcam_ = std::make_unique<WebcamCapture>(WebcamConfig{
        config_.backend, config_.deviceIndex, config_.width, config_.height,
        config_.pixelFormat, config_.fps });
    if (!webcam_->isOpened()) {
        std::cerr << "Failed to open camera" << std::endl;
        return false;
    }
    webcam_->startCapture();
    return true;
}

bool VideoPipeline::initConverter() {
    rgbConverter_ = createRgbConverter(RgbConverterType::Auto);
    if (!rgbConverter_->init(config_.width, config_.height)) {
        std::cerr << "Failed to initialize RGB converter (" << rgbConverter_->getName() << ")" << std::endl;
        return false;
    }
    std::cout << "RGB converter: " << rgbConverter_->getName() << std::endl;
    jpegDecoder_ = JpegDecoderFactory::create(config_.jpegDecoderType);
    if (!jpegDecoder_ || !jpegDecoder_->init(config_.width, config_.height)) {
        std::cerr << "Failed to initialize JPEG converter" << std::endl;
        return false;
    }
    return true;
}

bool VideoPipeline::initDetect() {
    faceDetector_ = std::make_unique<FaceDetector>();
    if (!faceDetector_->init()) {
        std::cerr << "Failed to initialize detector" << std::endl;
        return false;
    }

    float scaleFactor = config_.width >= 1280 ? 0.25f : (config_.width >= 720 ? 0.5f : 1);

    scaleConverter_ = createScaleConverter(ScaleConverterType::Auto);
    if (!scaleConverter_->init(config_.width, config_.height, scaleFactor)) {
        std::cerr << "Failed to initialize scale converter (" << scaleConverter_->getName() << ")" << std::endl;
        return false;
    }
    std::cout << "Face detection enabled (scale converter: " << scaleConverter_->getName() << ")" << std::endl;
    return true;
}

bool VideoPipeline::initOsd() {
    osdRenderer_ = std::make_unique<OsdRenderer>();
    std::string fontPath = config_.fontPath;
    if (fontPath.empty()) {
        fontPath = OsdRenderer::getDefaultFontPath();
    }
    if (!osdRenderer_->init(fontPath, config_.width, config_.height)) {
        std::cerr << "Failed to initialize OSD renderer" << std::endl;
        return false;
    }
    std::cout << "OSD enabled" << std::endl;
    return true;
}

bool VideoPipeline::initEncoder() {
    encoder_ = H264EncoderFactory::create(config_.encoderType);
    if (!encoder_->init(config_.width, config_.height, config_.fps, config_.bitrate)) {
        std::cerr << "Failed to initialize H264 encoder" << std::endl;
        return false;
    }
    return true;
}

bool VideoPipeline::initStream() {
    std::vector<uint8_t> audioAsc;
    int audioSampleRate = 0;
    int audioChannels = 0;
    unsigned audioBitrate = 0;

    if (config_.audio.enable && audioPipeline_) {
        audioAsc = audioPipeline_->getEncoder()->getAudioSpecificConfig();
        audioSampleRate = audioPipeline_->getSampleRate();
        audioChannels = config_.audio.channels;
        audioBitrate = static_cast<unsigned>(config_.audio.bitrate);
    }

    rtspServer_ = std::make_unique<RtspServer>();
    if (!rtspServer_->init(config_.rtspPort, encoder_->getSPS(), encoder_->getPPS(),
                           config_.width, config_.height, config_.bitrate,
                           audioAsc, audioSampleRate, audioChannels, audioBitrate)) {
        std::cerr << "Failed to initialize RTSP server" << std::endl;
        return false;
    }
    if (config_.audio.enable && audioPipeline_) {
        rtspServer_->setAudioSource(audioPipeline_->getAacQueue());
    }
    rtspServer_->setVideoSource(&h264Queue_);
    rtspServer_->start();
    return true;
}

void VideoPipeline::initRecord() {
    if (config_.enableRecord) {
        if (config_.recordFormat == WriterFormat::AAC) {
            config_.audio.enable = true;
        }

        std::string filename = "file_name";

        if (config_.enableFileManagement) {
            VideoFileManager::Config managerConfig;
            managerConfig.format = config_.recordFormat;
            managerConfig.basePath = "./record";
            managerConfig.filenamePrefix = config_.recordFilename;
            managerConfig.segment = config_.segmentConfig;
            managerConfig.disk = config_.diskConfig;
            managerConfig.loop = config_.loopConfig;
            auto manager = std::make_unique<VideoFileManager>(managerConfig);

            writer_ = std::make_unique<VideoWriterAdapter>(std::move(manager));
            filename = config_.recordFilename;

            if (config_.audio.enable && audioPipeline_) {
                if (!writer_->init(filename, config_.width, config_.height, config_.fps,
                                  encoder_->getSPS(), encoder_->getPPS(),
                                  audioPipeline_->getSampleRate(),
                                  config_.audio.channels,
                                  audioPipeline_->getEncoder()->getAudioSpecificConfig())) {
                    std::cerr << "Failed to initialize video writer" << std::endl;
                    writer_.reset();
                }
            } else {
                if (!writer_->init(filename, config_.width, config_.height, config_.fps,
                                  encoder_->getSPS(), encoder_->getPPS())) {
                    std::cerr << "Failed to initialize video writer" << std::endl;
                    writer_.reset();
                }
            }
        } else {
            writer_ = VideoWriterFactory::create(config_.recordFormat);
            if (config_.recordFormat == WriterFormat::AAC) {
                filename = config_.recordFilename + ".aac";
                if (audioPipeline_) {
                    if (!writer_->init(filename, 0, 0, 0, {}, {},
                                      audioPipeline_->getSampleRate(),
                                      config_.audio.channels,
                                      audioPipeline_->getEncoder()->getAudioSpecificConfig())) {
                        std::cerr << "Failed to initialize video writer" << std::endl;
                        writer_.reset();
                    }
                } else {
                    std::cerr << "AacWriter requires audio pipeline" << std::endl;
                    writer_.reset();
                }
            } else {
                filename = config_.recordFilename + ((config_.recordFormat == WriterFormat::MP4) ? ".mp4" : ".ts");
                if (config_.audio.enable && audioPipeline_) {
                    if (!writer_->init(filename, config_.width, config_.height, config_.fps,
                                      encoder_->getSPS(), encoder_->getPPS(),
                                      audioPipeline_->getSampleRate(),
                                      config_.audio.channels,
                                      audioPipeline_->getEncoder()->getAudioSpecificConfig())) {
                        std::cerr << "Failed to initialize video writer" << std::endl;
                        writer_.reset();
                    }
                } else {
                    if (!writer_->init(filename, config_.width, config_.height, config_.fps,
                                      encoder_->getSPS(), encoder_->getPPS())) {
                        std::cerr << "Failed to initialize video writer" << std::endl;
                        writer_.reset();
                    }
                }
            }
        }

        if (writer_) {
            std::string mode = config_.enableFileManagement ? "managed" : "single";
            std::string fmt;
            if (config_.recordFormat == WriterFormat::AAC) fmt = "AAC";
            else if (config_.recordFormat == WriterFormat::MPEGTS) fmt = "MPEG-TS";
            else fmt = "MP4";
            std::cout << fmt << " recording enabled (" << mode << "): " << filename << std::endl;
        }
    }
}

void VideoPipeline::startThreads() {
    captureThread_  = std::thread(&VideoPipeline::captureLoop,     this);
    convertThread_ = std::thread(&VideoPipeline::convertLoop,    this);
    if (config_.enableDetect) {
        detectThread_ = std::thread(&VideoPipeline::detectLoop, this);
    }
    if (config_.enableOsd) {
        osdThread_ = std::thread(&VideoPipeline::osdLoop, this);
    }
    encodeThread_ = std::thread(&VideoPipeline::encodeLoop, this);
    if (config_.enableRecord && writer_) {
        recordThread_ = std::thread(&VideoPipeline::recordLoop, this);
    }
    if (config_.audio.enable && audioPipeline_ && writer_) {
        audioPipeline_->attachWriter(writer_.get());
    }
}

void VideoPipeline::stop() {
    if (!running_) {
        return;
    }

    running_ = false;
    stopThreads();
    releaseResources();
}

void VideoPipeline::stopThreads() {
    captureQueue_.setBlocking(false);
    convertQueue_.setBlocking(false);
    detectQueue_.setBlocking(false);
    osdQueue_.setBlocking(false);
    h264Queue_.setBlocking(false);
    recordQueue_.setBlocking(false);

    if (captureThread_.joinable())    captureThread_.join();
    if (convertThread_.joinable())    convertThread_.join();
    if (detectThread_.joinable())     detectThread_.join();
    if (osdThread_.joinable())        osdThread_.join();
    if (encodeThread_.joinable())     encodeThread_.join();
    if (recordThread_.joinable())     recordThread_.join();

    if (audioPipeline_) {
        audioPipeline_->stop();
    }
}

void VideoPipeline::releaseResources() {
    if (webcam_) {
        webcam_->stopCapture();
    }
    if (faceDetector_) {
        faceDetector_->release();
    }
    if (osdRenderer_) {
        osdRenderer_->release();
    }
    if (rtspServer_) {
        rtspServer_->stop();
    }
    if (writer_) {
        writer_->close();
        writer_.reset();
    }
}

void VideoPipeline::captureLoop() {
    std::cout << "Capture thread started" << std::endl;

    std::chrono::steady_clock::time_point lastFrameTime_ = std::chrono::steady_clock::now();
    int streamTimeoutMs_ = 3000; // 3 seconds without frames indicates stream loss
    int consecutiveEmptyCount_ = 0;

    while (running_) {
        WebcamFrame frame = webcam_->read();

        if (!frame.empty()) {
            consecutiveEmptyCount_ = 0;
            lastFrameTime_ = std::chrono::steady_clock::now();
            captureQueue_.tryPush(std::move(frame));
            fpsCounters_[StageIdx::Capture]++;
        } else {
            // No frame - perform timeout and device exception detection
            consecutiveEmptyCount_++;
            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFrameTime_).count();

            if (elapsed > streamTimeoutMs_) {
                std::cerr << "Video stream timeout: no frames for " << elapsed << "ms" << std::endl;
                deviceLost_.store(true);
            }
            if (!webcam_->checkDeviceStatus()) {
                std::cerr << "Video capture device lost!" << std::endl;
                deviceLost_.store(true);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    std::cout << "Capture thread stopped" << std::endl;
}

void VideoPipeline::convertLoop() {
    std::cout << "Convert thread started" << std::endl;

    size_t outSize = config_.width * config_.height * 3 / 2;  // YUV420P
    bool success = false;

    while (running_) {
        WebcamFrame frame;

        if (!captureQueue_.pop(frame, kPopTimeoutMs)) {
            continue;
        }

        YuvData yuvData(std::vector<uint8_t>(outSize), frame.timestampUs, config_.width, config_.height);

        if (frame.isJpeg) {
            success = jpegDecoder_->toYUV420P(frame.data, frame.size, yuvData.yPlane, yuvData.uPlane, yuvData.vPlane);
        } else {
            if (config_.width * config_.height * 3 > frame.size) {
                std::cout << "Error RGB24 frame size: " << frame.size << std::endl;
                continue;
            }
            success = rgbConverter_->toYUV420P(frame.data, yuvData.yPlane, yuvData.uPlane, yuvData.vPlane);
        }

        if (!success) {
            continue;
        }
        
        convertQueue_.tryPush(std::move(yuvData));
        fpsCounters_[StageIdx::Convert]++;
    }

    std::cout << "Convert thread stopped" << std::endl;
}

void VideoPipeline::detectLoop() {
    std::cout << "Detect thread started" << std::endl;
    int frameCount = 0;
    const int detectInterval = 3;
    std::vector<FaceRectangle> faces;
    ScaledPic scaledPic;

    while (running_) {
        YuvData yuvData;

        if (!convertQueue_.pop(yuvData, kPopTimeoutMs)) {
            continue;
        }

        if (++frameCount % detectInterval == 0) {
            if (!scaleConverter_->convert(yuvData.yPlane, yuvData.uPlane, yuvData.vPlane, scaledPic)) {
                std::cerr << "Scale conversion failed, skipping frame" << std::endl;
            } else {
                faces = faceDetector_->detect(scaledPic.data, scaledPic.width, scaledPic.height, scaledPic.stride);
                for (auto& face : faces) {
                    face.x = static_cast<int>(face.x / scaledPic.scaleFactor);
                    face.y = static_cast<int>(face.y / scaledPic.scaleFactor);
                    face.width = static_cast<int>(face.width / scaledPic.scaleFactor);
                    face.height = static_cast<int>(face.height / scaledPic.scaleFactor);
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(facesMutex_);
            currentFaces_ = faces;
        }
        detectQueue_.tryPush(std::move(yuvData));
        fpsCounters_[StageIdx::Detect]++;
    }

    std::cout << "Detect thread stopped" << std::endl;
}

void VideoPipeline::osdLoop() {
    std::cout << "OSD thread started" << std::endl;

    std::string dateFormat = config_.osdTextFormat.empty() ? "%Y-%m-%d %H:%M:%S" : config_.osdTextFormat;
    time_t last = 0;

    while (running_) {
        YuvData yuvData;

        if (config_.enableDetect) {
            if (!detectQueue_.pop(yuvData, kPopTimeoutMs)) {
                continue;
            }
        } else {
            if (!convertQueue_.pop(yuvData, kPopTimeoutMs)) {
                continue;
            }
        }

        bool needRender = false;
        time_t now = time(nullptr);
        if (last != now || currentFaces_.size() > 0) {
           last = now;
           struct tm* tm_info = localtime(&now);
           char timestamp[64];
           strftime(timestamp, sizeof(timestamp), dateFormat.c_str(), tm_info);

           osdRenderer_->clearTexts();
           osdRenderer_->setText(timestamp, 10, 10, OsdColor::Auto, config_.fontSize);
           needRender = true;
        }

        if (config_.enableDetect) {
            osdRenderer_->clearLines();
            std::vector<FaceRectangle> faces;
            {
                std::lock_guard<std::mutex> lock(facesMutex_);
                faces = currentFaces_;
            }
            for (const auto& face : faces) {
                char confidence[10];
                sprintf(confidence, "%.2f", face.confidence);
                osdRenderer_->setText(confidence, face.x, face.y + 3, OsdColor::Green, 20);
                osdRenderer_->setRect(face.x, face.y, face.x + face.width, face.y + face.height, OsdColor::Red, 1);
                needRender = true;
            }
        }

        if (needRender) osdRenderer_->render();
        osdRenderer_->overlayToI420(yuvData.yPlane, yuvData.uPlane, yuvData.vPlane, config_.width, config_.height);

        osdQueue_.tryPush(std::move(yuvData));
        fpsCounters_[StageIdx::Osd]++;
    }

    std::cout << "OSD thread stopped" << std::endl;
}

void VideoPipeline::encodeLoop() {
    std::cout << "Encode thread started" << std::endl;

    while (running_) {
        YuvData yuvData;

        if (config_.enableOsd) {
            if (!osdQueue_.pop(yuvData, kPopTimeoutMs)) {
                continue;
            }
        } else if (config_.enableDetect) {
            if (!detectQueue_.pop(yuvData, kPopTimeoutMs)) {
                continue;
            }
        } else {
            if (!convertQueue_.pop(yuvData, kPopTimeoutMs)) {
                continue;
            }
        }

        auto nal = encoder_->encode(yuvData.yPlane, yuvData.uPlane, yuvData.vPlane, yuvData.timestampUs);

        // Drop the oldest NAL only when the queue is critically full (> 25/30).
        // A small backlog is normal; only discard under sustained back-pressure.
        if (h264Queue_.size() > 25) {
            EncodedFrame dropped;
            h264Queue_.tryPop(dropped);
            encodeDropCounter_++;
        }

        if (config_.enableRecord && writer_) {
            recordQueue_.tryPush(EncodedFrame(nal));
        }

        h264Queue_.tryPush(std::move(nal));
        fpsCounters_[StageIdx::Encode]++;
    }

    std::cout << "Encode thread stopped" << std::endl;
}

void VideoPipeline::recordLoop() {
    std::cout << "Video record thread started" << std::endl;

    while (running_) {
        EncodedFrame frame;

        if (!recordQueue_.pop(frame, kPopTimeoutMs)) {
            continue;
        }
        
        if (writer_ && writer_->isRecording()) {
            if (writer_->writeVideoFrame(frame) < 0) {
                std::cerr << "Warning: Failed to write video frame" << std::endl;
                break;
            }
        }
    }

    std::cout << "Video record thread stopped" << std::endl;
}

VideoPipeline::Stats VideoPipeline::getStats() {
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - lastFpsTime_).count();

    Stats stats = {};

    if (elapsed > 0) {
        stats.captureFps = static_cast<int>(fpsCounters_[StageIdx::Capture].load() / elapsed);
        stats.convertFps = static_cast<int>(fpsCounters_[StageIdx::Convert].load() / elapsed);
        stats.detectFps  = static_cast<int>(fpsCounters_[StageIdx::Detect].load()  / elapsed);
        stats.osdFps     = static_cast<int>(fpsCounters_[StageIdx::Osd].load()     / elapsed);
        stats.encodeFps  = static_cast<int>(fpsCounters_[StageIdx::Encode].load()  / elapsed);

        for (auto& c : fpsCounters_.counters) {
            c.store(0);
        }
        lastFpsTime_ = now;
    }

    stats.captureQueueSize = static_cast<int>(captureQueue_.size());
    stats.convertQueueSize = static_cast<int>(convertQueue_.size());
    stats.detectQueueSize  = static_cast<int>(detectQueue_.size());
    stats.osdQueueSize     = static_cast<int>(osdQueue_.size());
    stats.h264QueueSize    = static_cast<int>(h264Queue_.size());
    stats.encodeDrop       = static_cast<int>(encodeDropCounter_.exchange(0));

    if (rtspServer_ && rtspServer_->getVideoSource()) {
        auto* src = rtspServer_->getVideoSource();
        stats.streamDelivered = static_cast<int>(src->deliveredCount());
        stats.streamDrop      = static_cast<int>(src->dropCount());
    }

    // Audio stats
    if (audioPipeline_ && audioPipeline_->isRunning()) {
        auto audioStats = audioPipeline_->getStats();
        stats.audioCaptureFps = audioStats.captureFps;
        stats.audioEncodeFps = audioStats.encodeFps;
        stats.audioQueueSize = audioStats.queueSize;
    }

    return stats;
}
