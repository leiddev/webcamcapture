#ifndef VIDEO_PIPELINE_H
#define VIDEO_PIPELINE_H

#include <thread>
#include <atomic>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <vector>
#include <array>

#include "webcam_interface.h"
#include "frame_queue.h"
#include "rgb_converter.h"
#include "jpeg_decoder.h"
#include "jpeg_decoder_factory.h"
#include "h264_encoder.h"
#include "h264_encoder_factory.h"
#include "rtsp_server.h"
#include "osd_renderer.h"
#include "face_detector.h"
#include "video_writer_factory.h"
#include "video_file_manager.h"
#include "audio_pipeline.h"
#include "yuv_data.h"
#include "scale_converter.h"

using YuvFrameQueue  = FrameQueue<YuvData>;
using H264FrameQueue = FrameQueue<EncodedFrame>;

class VideoPipeline {
public:
    struct Config {
        CaptureBackend backend = CaptureBackend::VFW;
        int deviceIndex = 0;
        PixelFormat pixelFormat = PixelFormat::MJPG;
        int width = 1280;
        int height = 720;
        int fps = 30;
        int bitrate = 2000000;
        EncoderType encoderType = EncoderType::X264;
        JpegDecoderType jpegDecoderType = JpegDecoderType::ROCKCHIP_MPP;
        int rtspPort = 8554;
        bool enableOsd = false;
        bool enableDetect = false;
        bool enableRecord = false;
        WriterFormat recordFormat = WriterFormat::MP4;
        std::string recordFilename;
        std::string fontPath;
        int fontSize = 24;
        std::string osdTextFormat;

        // VideoFileManager configuration
        bool enableFileManagement = false;
        VideoFileManager::SegmentConfig segmentConfig;
        VideoFileManager::DiskConfig diskConfig;
        VideoFileManager::LoopConfig loopConfig;

        // Audio configuration
        AudioPipelineConfig audio;
    };

    struct Stats {
        int captureFps = 0;
        int convertFps = 0;
        int detectFps = 0;
        int osdFps = 0;
        int encodeFps = 0;
        int streamFps = 0;
        int captureQueueSize = 0;
        int convertQueueSize = 0;
        int detectQueueSize = 0;
        int osdQueueSize = 0;
        int h264QueueSize = 0;
        int encodeDrop = 0;
        int streamDelivered = 0;
        int streamDrop = 0;
        // Audio stats
        int audioCaptureFps = 0;
        int audioEncodeFps = 0;
        int audioQueueSize = 0;
    };

    VideoPipeline();
    ~VideoPipeline();

    bool start(const Config& config);
    void stop();

    bool isRunning() const { return running_; }
    bool wasDeviceLost() const { return deviceLost_.load(); }

    Stats getStats();

    RtspServer* getRtspServer() { return rtspServer_.get(); }

private:
    enum class StageIdx {
        Capture, Convert, Detect, Osd, Encode, Stream,
        Count
    };

    struct FpsCounters {
        std::array<std::atomic<int>, static_cast<int>(StageIdx::Count)> counters = {};

        std::atomic<int>& operator[](StageIdx idx) {
            return counters[static_cast<int>(idx)];
        }
        const std::atomic<int>& operator[](StageIdx idx) const {
            return counters[static_cast<int>(idx)];
        }
    };

    bool initCapture();
    bool initConverter();
    bool initDetect();
    bool initOsd();
    bool initEncoder();
    bool initStream();
    void initRecord();

    void startThreads();
    void stopThreads();
    void releaseResources();

    void captureLoop();
    void convertLoop();
    void detectLoop();
    void osdLoop();
    void encodeLoop();
    void recordLoop();

    std::unique_ptr<WebcamCapture> webcam_;
    std::unique_ptr<RgbConverter> rgbConverter_;
    std::unique_ptr<JpegDecoder> jpegDecoder_;
    std::unique_ptr<OsdRenderer> osdRenderer_;
    std::unique_ptr<FaceDetector> faceDetector_;
    std::unique_ptr<ScaleConverter> scaleConverter_;
    std::unique_ptr<H264Encoder> encoder_;
    std::unique_ptr<RtspServer> rtspServer_;
    std::unique_ptr<VideoWriter> writer_;
    std::unique_ptr<AudioPipeline> audioPipeline_;

    FrameQueue<WebcamFrame> captureQueue_{ 10 };
    YuvFrameQueue  convertQueue_{ 10 };
    YuvFrameQueue  detectQueue_{ 10 };
    YuvFrameQueue  osdQueue_{ 10 };
    H264FrameQueue h264Queue_{ 30 };
    H264FrameQueue recordQueue_{ 30 };

    std::vector<FaceRectangle> currentFaces_;
    std::mutex facesMutex_;

    std::thread captureThread_;
    std::thread convertThread_;
    std::thread detectThread_;
    std::thread osdThread_;
    std::thread encodeThread_;
    std::thread recordThread_;

    std::atomic<bool> running_;
    std::atomic<bool> deviceLost_{ false };

    Config config_;

    FpsCounters fpsCounters_;
    std::atomic<int> encodeDropCounter_{ 0 };

    std::chrono::steady_clock::time_point lastFpsTime_;

    static constexpr int kPopTimeoutMs = 100;
};

#endif // VIDEO_PIPELINE_H
