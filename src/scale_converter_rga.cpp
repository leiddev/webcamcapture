#include "scale_converter.h"

#ifdef __linux__

#include "im2d.hpp"
#include "RgaUtils.h"
#include "rga_buffer.h"

#include <cstring>
#include <iostream>
#include <sys/stat.h>

RgaScaleConverter::~RgaScaleConverter() {
}

bool RgaScaleConverter::init(int srcWidth, int srcHeight,
                              int dstWidth, int dstHeight) {
    srcW_ = srcWidth;
    srcH_ = srcHeight;
    dstW_ = dstWidth;
    dstH_ = dstHeight;

    scaleFactor_ = static_cast<float>(dstWidth) / static_cast<float>(srcWidth);

    srcFormat_ = RK_FORMAT_YCbCr_420_P;
    dstFormat_ = RK_FORMAT_BGR_888;

    size_t srcSize = srcW_ * srcH_ * get_bpp_from_format(srcFormat_);
    size_t dstSize = dstW_ * dstH_ * get_bpp_from_format(dstFormat_);

    if (!srcBuf_.allocate(srcSize))
        return false;

    if (!dstBuf_.allocate(dstSize))
        return false;

    if (!srcBuf_.import() || !dstBuf_.import())
        return false;

    srcImg_ = wrapbuffer_handle(srcBuf_.handle(), srcW_, srcH_, srcFormat_);
    dstImg_ = wrapbuffer_handle(dstBuf_.handle(), dstW_, dstH_, dstFormat_);

    return true;
}

bool RgaScaleConverter::init(int srcWidth, int srcHeight, float scaleFactor) {
    bool ret = init(
        srcWidth,
        srcHeight,
        static_cast<int>(srcWidth * scaleFactor),
        static_cast<int>(srcHeight * scaleFactor)
    );
    scaleFactor_ = scaleFactor;
    return ret;
}

bool RgaScaleConverter::convert(const uint8_t* srcY, const uint8_t* srcU, const uint8_t* srcV, ScaledPic& out) {

    // Copy the source image to the source buffer.
    memcpy(srcBuf_.data(), srcY, srcW_ * srcH_);
    memcpy(static_cast<uint8_t*>(srcBuf_.data()) + srcW_ * srcH_, srcU, srcW_ * srcH_ / 4);
    memcpy(static_cast<uint8_t*>(srcBuf_.data()) + srcW_ * srcH_ * 5 / 4, srcV, srcW_ * srcH_ / 4);

    im_rect srcRect = { 0, 0, srcW_, srcH_ };
    im_rect dstRect = { 0, 0, dstW_, dstH_ };

    // Call RGA to process the image.
    IM_STATUS ret = improcess(
        srcImg_, dstImg_, {},
        srcRect, dstRect, {},
        -1, nullptr, nullptr, IM_SYNC
    );
    if (ret != IM_STATUS_SUCCESS) {
        std::cerr << "RgaScaleConverter: running failed, " << imStrError((IM_STATUS)ret) << std::endl;
        return false;
    }

    out.data         = reinterpret_cast<uint8_t*>(dstBuf_.data());
    out.width        = dstW_;
    out.height       = dstH_;
    out.stride       = dstW_ * get_bpp_from_format(dstFormat_);
    out.scaleFactor  = scaleFactor_;
    return true;
}

bool RgaScaleConverter::isAvailable() const {
    IM_STATUS ret = imcheckHeader(RGA_CURRENT_API_HEADER_VERSION);
    if (ret != IM_STATUS_SUCCESS) {
        std::cerr << "RgaScaleConverter: imcheckHeader failed." << std::endl;
        return false;
    }
    struct stat st;
    return (stat("/dev/rga", &st) == 0);
}

#endif  // __linux__
