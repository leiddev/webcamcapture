#ifndef H264_ENCODER_H
#define H264_ENCODER_H

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>
#include <string>

#include "x264.h"

class H264Encoder {
public:
    struct EncodedFrame {
        uint8_t* data;
        size_t size;
        bool keyframe;
        int64_t pts;
        int64_t dts;
        
        EncodedFrame() : data(nullptr), size(0), keyframe(false), pts(0), dts(0) {}
    };

    H264Encoder();
    ~H264Encoder();

    bool init(int width, int height, int fps = 30, int bitrate = 2000000);
    void close();

    EncodedFrame encode(const uint8_t* i420Data);
    std::vector<EncodedFrame> encodeNals(const uint8_t* i420Data);
    void release(EncodedFrame& frame);

    std::vector<uint8_t> getSPS() const { return sps_; }
    std::vector<uint8_t> getPPS() const { return pps_; }

    void forceKeyFrame();

    bool isOpened() const { return encoder_ != nullptr; }
    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    int getFPS() const { return fps_; }

private:
    x264_t* encoder_;
    x264_param_t param_;
    x264_picture_t picIn_;
    x264_picture_t picOut_;

    int width_;
    int height_;
    int fps_;
    int bitrate_;

    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;

    bool initialized_;
    int frameCount_;
    bool forceKeyFrame_;

    bool extractSPS_PPS(x264_nal_t* nals, int nalCount);
};

#endif // H264_ENCODER_H
