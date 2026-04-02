#ifndef X264_ENCODER_H
#define X264_ENCODER_H

#include "h264_encoder.h"
#include "x264.h"

#include <vector>
#include <cstdint>
#include <string>

class X264Encoder : public H264Encoder {
public:
    X264Encoder();
    ~X264Encoder() override;

    bool init(int width, int height, int fps = 30, int bitrate = 2000000) override;
    void close() override;

    EncodedFrame encode(const uint8_t* i420Data) override;
    std::vector<EncodedFrame> encodeNals(const uint8_t* i420Data) override;

    std::vector<uint8_t> getSPS() const override { return sps_; }
    std::vector<uint8_t> getPPS() const override { return pps_; }

    void forceKeyFrame() override;

    bool isOpened() const override { return encoder_ != nullptr; }
    int getWidth() const override { return width_; }
    int getHeight() const override { return height_; }
    int getFPS() const override { return fps_; }

private:
    bool extractSPS_PPS(x264_nal_t* nals, int nalCount);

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
};

#endif // X264_ENCODER_H
