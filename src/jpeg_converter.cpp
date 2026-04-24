#include "jpeg_converter.h"

#include <cstring>
#include <iostream>
#include <libyuv.h>

JpegConverter::JpegConverter()
    : width_(0), height_(0), outputSize_(0) {
}

JpegConverter::~JpegConverter() {
}

bool JpegConverter::init(int width, int height) {
    width_ = width;
    height_ = height;
    outputSize_ = static_cast<size_t>(width) * height * 3 / 2;

    return true;
}

bool JpegConverter::toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out) {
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
