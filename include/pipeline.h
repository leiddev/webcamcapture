#ifndef VIDEO_PIPELINE_H
#define VIDEO_PIPELINE_H

#include <thread>
#include <atomic>
#include <memory>
#include <condition_variable>

#include "webcam_interface.h"
#include "frame_queue.h"
#include "yuv_converter.h"
#include "h264_encoder.h"
#include "rtsp_server.h"

class VideoPipeline {
public:
    struct Stats {
        int captureFps;
        int convertFps;
        int encodeFps;
        int streamFps;
        int captureQueueSize;
        int yuvQueueSize;
        int h264QueueSize;
    };

    VideoPipeline();
    ~VideoPipeline();

    bool start(int deviceIndex = 0, int width = 1280, int height = 720, int fps = 30, int bitrate = 2000000);
    void stop();

    bool isRunning() const { return running_; }

    Stats getStats();

    void setRtspPort(int port) { rtspPort_ = port; }
    RtspServer* getRtspServer() { return rtspServer_.get(); }

private:
    void captureLoop();
    void convertLoop();
    void encodeLoop();

    std::unique_ptr<WebcamCapture> webcam_;
    std::unique_ptr<YuvConverter> converter_;
    std::unique_ptr<H264Encoder> encoder_;
    std::unique_ptr<RtspServer> rtspServer_;

    FrameQueue<WebcamFrame> captureQueue_{ 10 };
    FrameQueue<std::vector<uint8_t>> yuvQueue_{ 10 };
    FrameQueue<H264Encoder::EncodedFrame> h264Queue_{ 10 };

    std::thread captureThread_;
    std::thread convertThread_;
    std::thread encodeThread_;

    std::atomic<bool> running_;

    int width_;
    int height_;
    int fps_;
    int bitrate_;
    int rtspPort_;

    std::atomic<int> captureFpsCounter_;
    std::atomic<int> convertFpsCounter_;
    std::atomic<int> encodeFpsCounter_;
    std::atomic<int> streamFpsCounter_;

    std::chrono::steady_clock::time_point lastFpsTime_;
};

#endif // VIDEO_PIPELINE_H
