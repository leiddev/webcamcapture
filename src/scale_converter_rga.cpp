#include "scale_converter.h"

#ifdef __linux__

#include "im2d.hpp"
#include "RgaUtils.h"
#include "dma_alloc.h"

#include <iostream>
#include <cstring>
#include <sys/stat.h>

RgaScaleConverter::~RgaScaleConverter() {
    if (dstHandle_) {
        releasebuffer_handle(dstHandle_);
        dstHandle_ = 0;
    }
    if (srcHandle_) {
        releasebuffer_handle(srcHandle_);
        srcHandle_ = 0;
    }
    if (srcBuf_) {
        dma_buf_free(srcBufSize_, &srcDmaFd_, srcBuf_);
        srcDmaFd_ = 0;
        srcBuf_ = nullptr;
    }
    if (dstBuf_) {
        dma_buf_free(dstBufSize_, &dstDmaFd_, dstBuf_);
        dstDmaFd_ = 0;
        dstBuf_ = nullptr;
    }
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

    srcBufSize_ = srcW_ * srcH_ * get_bpp_from_format(srcFormat_);
    dstBufSize_ = dstW_ * dstH_ * get_bpp_from_format(dstFormat_);

    /*
     * Allocate dma_buf within 4G from dma32_heap,
     * return dma_fd and virtual address.
     */
    int ret = dma_buf_alloc(DMA_HEAP_DMA32_UNCACHED_PATH, srcBufSize_, &srcDmaFd_, (void **)&srcBuf_);
    if (ret < 0) {
        std::cerr << "RgaScaleConverter: alloc src dma32_heap buffer failed (" << ret << ")!" << std::endl;
        srcDmaFd_ = 0;
        srcBuf_ = nullptr;
        return false;
    }

    ret = dma_buf_alloc(DMA_HEAP_DMA32_UNCACHED_PATH, dstBufSize_, &dstDmaFd_, (void **)&dstBuf_);
    if (ret < 0) {
        std::cerr << "RgaScaleConverter: alloc dst dma32_heap buffer failed (" << ret << ")!" << std::endl;
        dma_buf_free(srcBufSize_, &srcDmaFd_, srcBuf_);
        srcDmaFd_ = 0;
        srcBuf_ = nullptr;
        dstDmaFd_ = 0;
        dstBuf_ = nullptr;
        return false;
    }

    /*
     * Import the allocated dma_fd into RGA by calling
     * importbuffer_fd, and use the returned buffer_handle
     * to call RGA to process the image.
     */
    srcHandle_ = importbuffer_fd(srcDmaFd_, srcBufSize_);
    dstHandle_ = importbuffer_fd(dstDmaFd_, dstBufSize_);
    if (srcHandle_ == 0 || dstHandle_ == 0) {
        std::cerr << "RgaScaleConverter: importbuffer failed!" << std::endl;
        dma_buf_free(srcBufSize_, &srcDmaFd_, srcBuf_);
        srcDmaFd_ = 0;
        srcBuf_ = nullptr;
        dma_buf_free(dstBufSize_, &dstDmaFd_, dstBuf_);
        dstDmaFd_ = 0;
        dstBuf_ = nullptr;
        return false;
    }

    srcImg_ = wrapbuffer_handle(srcHandle_, srcW_, srcH_, srcFormat_);
    dstImg_ = wrapbuffer_handle(dstHandle_, dstW_, dstH_, dstFormat_);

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

bool RgaScaleConverter::convert(const uint8_t* dataIn, ScaledPic& out) {

    // Copy the source image to the source buffer.
    memcpy(srcBuf_, dataIn, srcBufSize_);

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

    out.data   = reinterpret_cast<uint8_t*>(dstBuf_);
    out.width  = dstW_;
    out.height = dstH_;
    out.stride = dstW_ * get_bpp_from_format(dstFormat_);
    out.scaleFactor = scaleFactor_;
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
