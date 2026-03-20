#include "yuv_converter.h"

#include <cstring>
#include <iostream>

YuvConverter::YuvConverter()
    : width_(0), height_(0), format_(OutputFormat::I420), outputSize_(0) {
}

YuvConverter::~YuvConverter() {
}

bool YuvConverter::init(int width, int height, OutputFormat format) {
    width_ = width;
    height_ = height;
    format_ = format;

    if (format == OutputFormat::I420) {
        outputSize_ = calculateI420Size(width, height);
    } else {
        outputSize_ = calculateNV12Size(width, height);
    }

    return true;
}

bool YuvConverter::convert(const uint8_t* srcData, int srcWidth, int srcHeight,
                         uint8_t* dstYuv) {
    if (!srcData || !dstYuv || srcWidth <= 0 || srcHeight <= 0) {
        return false;
    }

    if (srcWidth == width_ && srcHeight == height_) {
        if (format_ == OutputFormat::I420) {
            return convertRgbToI420(srcData, dstYuv);
        }
    }

    return false;
}

bool YuvConverter::convertRgbToI420(const uint8_t* rgb24, uint8_t* i420Out) {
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

bool YuvConverter::convertJpegToI420(const uint8_t* jpegData, size_t jpegSize,
                                    uint8_t* i420Out) {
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
