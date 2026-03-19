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
#include "yuv_converter.h"
#include "h264_encoder.h"
#include "rtsp_server.h"
#include "osd_renderer.h"
#include "face_detector.h"
#include "mp4_writer.h"

using YuvFrameQueue  = FrameQueue<std::vector<uint8_t>>;
using H264FrameQueue = FrameQueue<H264Encoder::EncodedFrame>;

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
        int rtspPort = 8554;
        bool enableOsd = false;
        bool enableDetect = false;
        bool enableMp4Record = false;
        std::string mp4Filename;
        std::string fontPath;
        int fontSize = 24;
        std::string osdTextFormat;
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
    };

    VideoPipeline();
    ~VideoPipeline();

    bool start(const Config& config);
    void stop();

    bool isRunning() const { return running_; }

    Stats getStats();

    RtspServer* getRtspServer() { return rtspServer_.get(); }

private:
    enum class StageIdx {
        Capture, Convert, Detect, Osd, Encode, Stream, Count,
        StageCount
    };

    struct FpsCounters {
        std::array<std::atomic<int>, static_cast<int>(StageIdx::StageCount)> counters = {};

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
    void initMp4Record();

    void startThreads();
    void stopThreads();
    void releaseResources();

    void captureLoop();
    void convertLoop();
    void detectLoop();
    void osdLoop();
    void encodeLoop();
    void mp4RecordLoop();

    std::unique_ptr<WebcamCapture> webcam_;
    std::unique_ptr<YuvConverter> converter_;
    std::unique_ptr<OsdRenderer> osdRenderer_;
    std::unique_ptr<FaceDetector> faceDetector_;
    std::unique_ptr<H264Encoder> encoder_;
    std::unique_ptr<RtspServer> rtspServer_;
    std::unique_ptr<Mp4Writer> mp4Writer_;

    FrameQueue<WebcamFrame> captureQueue_{ 10 };
    YuvFrameQueue  convertQueue_{ 10 };
    YuvFrameQueue  detectQueue_{ 10 };
    YuvFrameQueue  osdQueue_{ 10 };
    H264FrameQueue h264Queue_{ 30 };
    H264FrameQueue mp4Queue_{ 30 };

    std::vector<FaceRectangle> currentFaces_;
    std::mutex facesMutex_;

    std::thread captureThread_;
    std::thread convertThread_;
    std::thread detectThread_;
    std::thread osdThread_;
    std::thread encodeThread_;
    std::thread mp4RecordThread_;

    std::atomic<bool> running_;

    Config config_;

    FpsCounters fpsCounters_;
    std::atomic<int> encodeDropCounter_{ 0 };

    std::chrono::steady_clock::time_point lastFpsTime_;

    static constexpr int kPopTimeoutMs = 100;
};

#endif // VIDEO_PIPELINE_H
