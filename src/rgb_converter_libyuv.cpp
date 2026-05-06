#include "rgb_converter.h"

#include <libyuv.h>

bool LibyuvRgbConverter::init(int width, int height) {
    width_ = width;
    height_ = height;
    return true;
}

bool LibyuvRgbConverter::toYUV420P(const uint8_t* rgb24, uint8_t* i420Out) {
    if (!rgb24 || !i420Out) {
        return false;
    }

    uint8_t* yPlane = i420Out;
    uint8_t* uPlane = i420Out + width_ * height_;
    uint8_t* vPlane = uPlane + (width_ * height_ / 4);

    return libyuv::RGB24ToI420(
        rgb24, width_ * 3,
        yPlane, width_,
        uPlane, width_ / 2,
        vPlane, width_ / 2,
        width_, height_
    ) == 0;
}
