#ifdef __linux__

#include "rockchip_jpeg_decoder.h"

#include <iostream>
#include <cstring>

#define MPP_ALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))

static inline void copy_plane(uint8_t* dst, int dstStride,
                              const uint8_t* src, int srcStride,
                              int width, int height) {
    if (dstStride == srcStride && dstStride == width) {
        memcpy(dst, src, static_cast<size_t>(width) * height);
    } else {
        for (int r = 0; r < height; ++r) {
            memcpy(dst + r * dstStride, src + r * srcStride, width);
        }
    }
}

RockchipJpegDecoder::RockchipJpegDecoder()
    : width_(0), height_(0), horStride_(0), verStride_(0), initialized_(false) {
}

RockchipJpegDecoder::~RockchipJpegDecoder() {
    close();
}

bool RockchipJpegDecoder::init(int width, int height) {
    width_ = width;
    height_ = height;
    horStride_ = MPP_ALIGN(width_, 16);
    verStride_ = MPP_ALIGN(height_, 16);

    MPP_RET ret = MPP_OK;

    // 1. Create MPP context and MPI
    ret = mpp_create(&ctx_, &mpi_);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_create failed (" << ret << ")" << std::endl;
        return false;
    }

    // 2. Initialize as MJPEG decoder
    ret = mpp_init(ctx_, MPP_CTX_DEC, MPP_VIDEO_CodingMJPEG);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_init failed (" << ret << ")" << std::endl;
        mpp_destroy(ctx_);
        ctx_ = nullptr;
        return false;
    }

    // 3. Allocate buffer group with DRM allocator
    ret = mpp_buffer_group_get_internal(&bufGrp_,
        MPP_BUFFER_TYPE_DRM | MPP_BUFFER_FLAGS_CACHABLE);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: buf_group get failed (" << ret << ")" << std::endl;
        mpp_destroy(ctx_);
        ctx_ = nullptr;
        return false;
    }

    // 4. Allocate frame buffer (YUV420: 1.5 bytes per pixel, but reserve 2x for safety)
    size_t frmSize = static_cast<size_t>(horStride_) * verStride_ * 2;
    ret = mpp_buffer_get(bufGrp_, &frmBuf_, frmSize);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: frame buffer alloc failed (" << ret << ")" << std::endl;
        close();
        return false;
    }

    // 5. Allocate packet buffer for input JPEG data
    size_t pktSize = static_cast<size_t>(width_) * height_ * 4;
    ret = mpp_buffer_get(bufGrp_, &pktBuf_, pktSize);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: packet buffer alloc failed (" << ret << ")" << std::endl;
        close();
        return false;
    }

    // 6. Set output format to YUV420P
    MppFrameFormat outputFmt = MPP_FMT_YUV420P;
    ret = mpi_->control(ctx_, MPP_DEC_SET_OUTPUT_FORMAT, &outputFmt);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: set output format failed (" << ret << ")" << std::endl;
        close();
        return false;
    }

    initialized_ = true;
    return true;
}

bool RockchipJpegDecoder::toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out) {
    if (!initialized_ || !jpegData || jpegSize == 0 || !i420Out) {
        return false;
    }

    if (ctx_ == nullptr || mpi_ == nullptr) {
        return false;
    }

    auto mpi = static_cast<MppApi*>(mpi_);

    // 1. Copy JPEG data into packet buffer
    void* pktPtr = mpp_buffer_get_ptr(pktBuf_);
    size_t pktCapacity = mpp_buffer_get_size(pktBuf_);
    if (jpegSize > pktCapacity) {
        std::cerr << "RockchipJpegDecoder: JPEG size " << jpegSize
                  << " exceeds packet buffer " << pktCapacity << std::endl;
        return false;
    }
    memcpy(pktPtr, jpegData, jpegSize);

    // 2. Create and configure MppPacket
    MppPacket pkt = nullptr;
    mpp_packet_init_with_buffer(&pkt, pktBuf_);
    //mpp_packet_set_data(pkt, pktPtr);
    //mpp_packet_set_size(pkt, jpegSize);
    //mpp_packet_set_pos(pkt, pktPtr);
    mpp_packet_set_length(pkt, jpegSize);

    // 3. Send packet to decoder
    MPP_RET ret = mpi->decode_put_packet(ctx_, pkt);
    mpp_packet_deinit(&pkt);

    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: decode_put_packet failed (" << ret << ")" << std::endl;
        return false;
    }

    // 4. Retrieve decoded frame with retry on timeout
    MppFrame frame = nullptr;
    int retry = kRetryTimes;

    while (retry-- > 0) {
        ret = mpi->decode_get_frame(ctx_, &frame);
        if (ret == MPP_ERR_TIMEOUT) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        if (ret != MPP_OK) {
            std::cerr << "RockchipJpegDecoder: decode_get_frame failed (" << ret << ")" << std::endl;
            return false;
        }
        if (frame) {
            break;
        }
    }

    if (!frame) {
        std::cerr << "RockchipJpegDecoder: no frame output after " << kRetryTimes << " retries" << std::endl;
        return false;
    }

    // 5. Check for info change (resolution change during decoding)
    if (mpp_frame_get_info_change(frame)) {
        std::cerr << "RockchipJpegDecoder: info change detected, not supported" << std::endl;
        mpp_frame_deinit(&frame);
        return false;
    }

    // 6. Extract YUV data from MppFrame
    MppBuffer frameBuf = mpp_frame_get_buffer(frame);
    if (!frameBuf) {
        std::cerr << "RockchipJpegDecoder: frame has no buffer" << std::endl;
        mpp_frame_deinit(&frame);
        return false;
    }

    void* buf = mpp_buffer_get_ptr(frameBuf);
    int frameHorStride = static_cast<int>(mpp_frame_get_hor_stride(frame));
    int frameVerStride = static_cast<int>(mpp_frame_get_ver_stride(frame));

    // 7. Copy Y plane
    const uint8_t* srcY = static_cast<const uint8_t*>(buf);
    uint8_t* dstY = i420Out;
    copy_plane(dstY, width_,
               srcY, frameHorStride,
               width_, height_);

    // 8. Copy U plane (stored at Y + Y_size in YUV420P)
    size_t ySize = static_cast<size_t>(frameHorStride) * frameVerStride;
    const uint8_t* srcU = srcY + ySize;
    uint8_t* dstU = i420Out + static_cast<size_t>(width_) * height_;
    copy_plane(dstU, width_ / 2,
               srcU, frameHorStride,
               width_ / 2, height_ / 2);

    // 9. Copy V plane (stored after U)
    size_t uSize = ySize / 4;
    const uint8_t* srcV = srcU + uSize;
    uint8_t* dstV = dstU + (static_cast<size_t>(width_) * height_ / 4);
    copy_plane(dstV, width_ / 2,
               srcV, frameHorStride,
               width_ / 2, height_ / 2);

    mpp_frame_deinit(&frame);
    return true;
}

void RockchipJpegDecoder::close() {
    if (ctx_) {
        mpp_destroy(ctx_);
        ctx_ = nullptr;
        mpi_ = nullptr;
    }
    if (frmBuf_) {
        mpp_buffer_put(frmBuf_);
        frmBuf_ = nullptr;
    }
    if (pktBuf_) {
        mpp_buffer_put(pktBuf_);
        pktBuf_ = nullptr;
    }
    if (bufGrp_) {
        mpp_buffer_group_put(bufGrp_);
        bufGrp_ = nullptr;
    }
    initialized_ = false;
}

#endif // __linux__
