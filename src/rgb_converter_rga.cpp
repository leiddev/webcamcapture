#include "rgb_converter.h"

#ifdef __linux__

#include "im2d.hpp"
#include "RgaUtils.h"
#include "rga_buffer.h"

#include <cstring>
#include <iostream>
#include <sys/stat.h>

RgaRgbConverter::~RgaRgbConverter() {
}

bool RgaRgbConverter::init(int width, int height) {
    width_ = width;
    height_ = height;

    srcFormat_ = RK_FORMAT_BGR_888;       // RGA treats RGB24 as BGR_888
    dstFormat_ = RK_FORMAT_YCbCr_420_P;    // I420 / YUV420P planar

    size_t srcSize = width_ * height_ * 3;            // RGB24
    size_t dstSize = width_ * height_ * 3 / 2;        // YUV420P

    if (!srcBuf_.allocate(srcSize))
        return false;
    if (!dstBuf_.allocate(dstSize))
        return false;
    if (!srcBuf_.import() || !dstBuf_.import())
        return false;

    srcImg_ = wrapbuffer_handle(srcBuf_.handle(), width_, height_, srcFormat_);
    dstImg_ = wrapbuffer_handle(dstBuf_.handle(), width_, height_, dstFormat_);

    return true;
}

bool RgaRgbConverter::toYUV420P(const uint8_t* rgb24, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) {
    if (!rgb24 || !yPlane || !uPlane || !vPlane)
        return false;

    // Copy RGB24 input into the pre-allocated source buffer.
    memcpy(srcBuf_.data(), rgb24, srcBuf_.size());

    im_rect srcRect = { 0, 0, width_, height_ };
    im_rect dstRect = { 0, 0, width_, height_ };

    IM_STATUS ret = improcess(
        srcImg_, dstImg_, {},
        srcRect, dstRect, {},
        -1, nullptr, nullptr, IM_SYNC
    );
    if (ret != IM_STATUS_SUCCESS) {
        std::cerr << "RgaRgbConverter: convert failed, " << imStrError(ret) << std::endl;
        return false;
    }

    memcpy(yPlane, dstBuf_.data(), width_ * height_);
    memcpy(uPlane, static_cast<uint8_t*>(dstBuf_.data()) + width_ * height_, width_ * height_ / 4);
    memcpy(vPlane, static_cast<uint8_t*>(dstBuf_.data()) + width_ * height_ * 5 / 4, width_ * height_ / 4);

    return true;
}

bool RgaRgbConverter::isAvailable() const {
    IM_STATUS ret = imcheckHeader(RGA_CURRENT_API_HEADER_VERSION);
    if (ret != IM_STATUS_SUCCESS) {
        std::cerr << "RgaRgbConverter: imcheckHeader failed." << std::endl;
        return false;
    }
    struct stat st;
    return (stat("/dev/rga", &st) == 0);
}

#endif  // __linux__
