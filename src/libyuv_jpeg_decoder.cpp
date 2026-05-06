#include "libyuv_jpeg_decoder.h"

#include <cstring>
#include <iostream>
#include <libyuv.h>

LibyuvJpegDecoder::LibyuvJpegDecoder()
    : width_(0), height_(0) {
}

LibyuvJpegDecoder::~LibyuvJpegDecoder() {
}

bool LibyuvJpegDecoder::init(int width, int height) {
    width_ = width;
    height_ = height;

    return true;
}

bool LibyuvJpegDecoder::toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out) {
    if (!jpegData || jpegSize == 0 || !i420Out) {
        return false;
    }

    uint8_t* yPlane = i420Out;
    uint8_t* uPlane = i420Out + width_ * height_;
    uint8_t* vPlane = uPlane + (width_ * height_ / 4);

    int result = libyuv::MJPGToI420(
        jpegData, jpegSize,
        yPlane, width_,
        uPlane, width_ / 2,
        vPlane, width_ / 2,
        width_, height_,
        width_, height_
    );

    if (result != 0) {
        std::cerr << "MJPEG decode failed: " << result << std::endl;
        return false;
    }

    return true;
}
