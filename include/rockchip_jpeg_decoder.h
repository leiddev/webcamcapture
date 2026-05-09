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
    bool toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) override;

    void close();

private:
    static void copyNv12ToI420(const uint8_t* nv12, int horStride, int verStride,
                               uint8_t* outY, uint8_t* outU, uint8_t* outV,
                               int width, int height);
    MppCtx ctx_ = nullptr;
    MppApi* mpi_ = nullptr;
    MppBufferGroup buffGrp_ = nullptr;
    MppBuffer frmBuf_ = nullptr;
    MppFrame frame_ = nullptr;

    int width_ = 0;
    int height_ = 0;
    int horStride_ = 0;
    int verStride_ = 0;
    bool initialized_ = false;
};

#endif // __linux__

#endif // ROCKCHIP_JPEG_DECODER_H
