#ifndef ROCKCHIP_JPEG_DECODER_H
#define ROCKCHIP_JPEG_DECODER_H

#include "jpeg_decoder.h"

#ifdef __linux__

#include "rk_mpi.h"
#include "mpp_buffer.h"
#include "mpp_frame.h"
#include "mpp_packet.h"

#include <cstdint>
#include <thread>
#include <chrono>

class RockchipJpegDecoder : public JpegDecoder {
public:
    RockchipJpegDecoder();
    ~RockchipJpegDecoder() override;

    bool init(int width, int height) override;
    int getWidth() const override { return width_; }
    int getHeight() const override { return height_; }
    bool toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out) override;

    void close();

private:
    void copyYuv420pToI420(const uint8_t* yuv420p, int stride, uint8_t* i420Out,
                           int width, int height);

    MppCtx ctx_ = nullptr;
    MppApi* mpi_ = nullptr;
    MppBufferGroup frm_grp_ = nullptr;
    MppBufferGroup pkt_grp_ = nullptr;
    MppFrameFormat format_ = MPP_FMT_YUV420P;

    int width_ = 0;
    int height_ = 0;
    int horStride_ = 0;
    int verStride_ = 0;
    bool initialized_ = false;
};

#endif // __linux__

#endif // ROCKCHIP_JPEG_DECODER_H
