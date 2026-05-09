#include "rgb_converter.h"

#include <libyuv.h>

bool LibyuvRgbConverter::init(int width, int height) {
    width_ = width;
    height_ = height;
    return true;
}

bool LibyuvRgbConverter::toYUV420P(const uint8_t* rgb24, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) {
    if (!rgb24 || !yPlane || !uPlane || !vPlane) {
        return false;
    }

    int ret = libyuv::RGB24ToI420(
        rgb24, width_ * 3,
        yPlane, width_,
        uPlane, width_ / 2,
        vPlane, width_ / 2,
        width_, height_
    );

    return  ret == 0;
}
