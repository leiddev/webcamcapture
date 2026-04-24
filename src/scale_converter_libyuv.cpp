#include "scale_converter.h"
#include <libyuv.h>

bool LibyuvScaleConverter::init(int srcWidth, int srcHeight,
                                int dstWidth, int dstHeight) {
    srcW_ = srcWidth;
    srcH_ = srcHeight;
    dstW_ = dstWidth;
    dstH_ = dstHeight;

    scaleFactor_ = static_cast<float>(dstWidth) / static_cast<float>(srcWidth);

    scaledBuf_.resize(dstW_ * dstH_ * 3 / 2);
    rgbBuf_.resize(dstW_ * dstH_ * 3);
    return true;
}

bool LibyuvScaleConverter::init(int srcWidth, int srcHeight, float scaleFactor) {
    bool ret = init(
        srcWidth,
        srcHeight,
        static_cast<int>(srcWidth * scaleFactor),
        static_cast<int>(srcHeight * scaleFactor)
    );
    scaleFactor_ = scaleFactor;
    return ret;
}

bool LibyuvScaleConverter::convert(const uint8_t* dataIn, ScaledPic& out) {
    const int srcYSize = srcW_ * srcH_;
    const int srcUSize = srcYSize / 4;
    const uint8_t* srcY = dataIn;
    const uint8_t* srcU = dataIn + srcYSize;
    const uint8_t* srcV = dataIn + srcYSize + srcUSize;
    
    const int dstYSize = dstW_ * dstH_;
    const int dstUSize = dstYSize / 4;
    uint8_t* sY = scaledBuf_.data();
    uint8_t* sU = scaledBuf_.data() + dstYSize;
    uint8_t* sV = scaledBuf_.data() + dstYSize + dstUSize;

    libyuv::I420Scale(
        srcY, srcW_,
        srcU, srcW_ >> 1,
        srcV, srcW_ >> 1,
        srcW_, srcH_,
        sY, dstW_,
        sU, dstW_ >> 1,
        sV, dstW_ >> 1,
        dstW_, dstH_,
        libyuv::kFilterNone
    );

    libyuv::I420ToRGB24(
        sY, dstW_,
        sU, dstW_ >> 1,
        sV, dstW_ >> 1,
        rgbBuf_.data(),
        dstW_ * 3,
        dstW_, dstH_
    );

    out.data   = rgbBuf_.data();
    out.width  = dstW_;
    out.height = dstH_;
    out.stride = dstW_ * 3;
    out.scaleFactor = scaleFactor_;
    return true;
}
