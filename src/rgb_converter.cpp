#include "rgb_converter.h"

#include <cstring>
#include <iostream>
#include <libyuv.h>

RgbConverter::RgbConverter()
    : width_(0), height_(0), outputSize_(0) {
}

RgbConverter::~RgbConverter() {
}

bool RgbConverter::init(int width, int height) {
    width_ = width;
    height_ = height;
    outputSize_ = static_cast<size_t>(width) * height * 3 / 2;

    return true;
}

bool RgbConverter::toYUV420P(const uint8_t* rgb24, uint8_t* i420Out) {
    if (!rgb24 || !i420Out) {
        return false;
    }

    uint8_t* yPlane = i420Out;
    uint8_t* uPlane = i420Out + width_ * height_;
    uint8_t* vPlane = uPlane + (width_ * height_ / 4);

    int result = libyuv::RGB24ToI420(
        rgb24, width_ * 3,
        yPlane, width_,
        uPlane, width_ / 2,
        vPlane, width_ / 2,
        width_, height_
    );

    return result == 0;
}
