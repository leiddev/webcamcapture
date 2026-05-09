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

bool LibyuvJpegDecoder::toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* yPlane, uint8_t* uPlane, uint8_t* vPlane) {
    if (!jpegData || jpegSize == 0 || !yPlane || !uPlane || !vPlane) {
        return false;
    }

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
