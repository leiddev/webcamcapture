#ifndef VIDEO_PIPELINE_H
#define VIDEO_PIPELINE_H

#include <thread>
#include <atomic>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <vector>

#include "webcam_interface.h"
#include "frame_queue.h"
#include "yuv_converter.h"
#include "h264_encoder.h"
#include "rtsp_server.h"
#include "osd_renderer.h"
#include "face_detector.h"
#include "mp4_writer.h"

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
        int captureFps;
        int convertFps;
        int detectFps;
        int osdFps;
        int encodeFps;
        int streamFps;
        int captureQueueSize;
        int convertQueueSize;
        int detectQueueSize;
        int osdQueueSize;
        int h264QueueSize;
        int encodeDrop;
        int streamDelivered;
        int streamDrop;
    };

    VideoPipeline();
    ~VideoPipeline();

    bool start(const Config& config);
    void stop();

    bool isRunning() const { return running_; }

    Stats getStats();

    RtspServer* getRtspServer() { return rtspServer_.get(); }

private:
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
    FrameQueue<std::vector<uint8_t>> convertQueue_{ 10 };
    FrameQueue<std::vector<uint8_t>> detectQueue_{ 10 };
    FrameQueue<std::vector<uint8_t>> osdQueue_{ 10 };
    FrameQueue<H264Encoder::EncodedFrame> h264Queue_{ 30 };
    FrameQueue<H264Encoder::EncodedFrame> mp4Queue_{ 30 };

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

    std::atomic<int> captureFpsCounter_;
    std::atomic<int> convertFpsCounter_;
    std::atomic<int> detectFpsCounter_;
    std::atomic<int> osdFpsCounter_;
    std::atomic<int> encodeFpsCounter_;
    std::atomic<int> streamFpsCounter_;
    std::atomic<int> encodeDropCounter_;

    std::chrono::steady_clock::time_point lastFpsTime_;
};

#endif // VIDEO_PIPELINE_H
