#ifndef ROCKCHIP_ENCODER_H
#define ROCKCHIP_ENCODER_H

#ifdef __linux__

#include "h264_encoder.h"

#include <vector>
#include <cstdint>
#include <string>
#include <cstddef>

class RockchipEncoder : public H264Encoder {
public:
    RockchipEncoder();
    ~RockchipEncoder() override;

    bool init(int width, int height, int fps = 30, int bitrate = 2000000) override;
    void close() override;

    EncodedFrame encode(const uint8_t* i420Data) override;
    std::vector<EncodedFrame> encodeNals(const uint8_t* i420Data) override;

    std::vector<uint8_t> getSPS() const override { return sps_; }
    std::vector<uint8_t> getPPS() const override { return pps_; }

    void forceKeyFrame() override;

    bool isOpened() const override { return ctx_ != nullptr; }
    int getWidth() const override { return width_; }
    int getHeight() const override { return height_; }
    int getFPS() const override { return fps_; }

private:
    void extractSPSPPS(const uint8_t* data, size_t len);

    void* ctx_;           // MppCtx
    void* mpi_;           // MppApi*
    void* cfg_;           // MppEncCfg
    void* bufGrp_;        // MppBufferGroup
    void* frmBuf_;        // MppBuffer - input frame
    void* pktBuf_;        // MppBuffer - output packet
    void* hdrPkt_;        // MppPacket - SPS/PPS header

    int width_;
    int height_;
    int fps_;
    int bitrate_;
    int frameCount_;
    bool forceKeyFrame_;
    bool initialized_;

    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
};

#endif // __linux__
#endif // ROCKCHIP_ENCODER_H
