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

    ret = mpp_create(&ctx_, &mpi_);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_create failed: " << ret << std::endl;
        return false;
    }

    ret = mpp_init(ctx_, MPP_CTX_DEC, MPP_VIDEO_CodingMJPEG);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_init failed: " << ret << std::endl;
        return false;
    }

    ret = mpp_buffer_group_get_internal(&buffGrp_, MPP_BUFFER_TYPE_ION);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_buffer_group_get_internal failed: " << ret << std::endl;
        return false;
    }

    /*
    * NOTE: For jpeg could have YUV420 and YUV422 the buffer should be
    * larger for output. And the buffer dimension should align to 16.
    * YUV420 buffer is 3/2 times of w*h.
    * YUV422 buffer is 2 times of w*h.
    * So create larger buffer with 2 times w*h.
    */
    size_t frameSize = horStride_ * verStride_ * 2;

    ret = mpp_buffer_get(buffGrp_, &frmBuf_, frameSize);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_buffer_get frm failed: " << ret << std::endl;
        return false;
    }

    ret = mpp_frame_init(&frame_);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_frame_init failed: " << ret << std::endl;
        return false;
    }
    mpp_frame_set_buffer(frame_, frmBuf_);

    /* NOTE: change output format before jpeg decoding */
    MppFrameFormat format = MPP_FMT_YUV420P;
    if (MPP_FRAME_FMT_IS_YUV(format) || MPP_FRAME_FMT_IS_RGB(format)) {
        ret = mpi_->control(ctx_, MPP_DEC_SET_OUTPUT_FORMAT, &format);
        if (ret != MPP_OK) {
            std::cerr << "RockchipJpegDecoder: failed to set output format " << format << std::endl;
            return false;
        }
    }

    initialized_ = true;
    return true;
}

void RockchipJpegDecoder::copyYuv420pToI420(const uint8_t* yuv420p, int stride,
                                             uint8_t* i420Out,
                                             int width, int height) {
    if (0) 
    {
        RK_U32 i;
        RK_U32 h_stride = stride;
        RK_U32 v_stride = height;
        const RK_U8 *base_y = yuv420p;
        const RK_U8 *base_c = yuv420p + h_stride * v_stride;

        FILE* fp = fopen("/tmp/debug_yuv.y", "wb");

        //fwrite(yuv420p, 1, width * height * 3 / 2, fp);
#if 1
        for (i = 0; i < height; i++, base_y += h_stride) {
            fwrite(base_y, 1, width, fp);
        }
        for (i = 0; i < height / 2; i++, base_c += h_stride / 2) {
            fwrite(base_c, 1, width / 2, fp);
        }
        for (i = 0; i < height / 2; i++, base_c += h_stride / 2) {
            fwrite(base_c, 1, width / 2, fp);
        }
#endif
        std::cerr << "DEBUG: saved Y/U/V to /tmp/debug_yuv.y"
                  << " stride=" << stride << " h_stride=" << h_stride << " v_stride=" << v_stride
                  << " width=" << width << " height=" << height << std::endl;
        fclose(fp);
    }

    const uint8_t* yPlane = yuv420p;
    const uint8_t* uPlane = yuv420p + stride * verStride_;
    const uint8_t* vPlane = uPlane + (stride * verStride_ / 4);

    uint8_t* outY = i420Out;
    uint8_t* outU = i420Out + width_ * height_;
    uint8_t* outV = outU + (width_ * height_ / 4);

    copy_plane(outY, width_, yPlane, stride, width_, height_);

    int uvHeight = height_ / 2;
    int uvStride = stride / 2;

    copy_plane(outU, width_ / 2, uPlane, uvStride, width_ / 2, uvHeight);
    copy_plane(outV, width_ / 2, vPlane, uvStride, width_ / 2, uvHeight);
}

bool RockchipJpegDecoder::toYUV420P(const uint8_t* jpegData, size_t jpegSize, uint8_t* i420Out) {
    if (!initialized_ || !jpegData || jpegSize == 0 || !i420Out) {
        return false;
    }

    if (ctx_ == nullptr || mpi_ == nullptr) {
        return false;
    }

    MPP_RET ret = MPP_OK;
    MppBuffer pktBuf = nullptr;
    MppPacket packet = nullptr;
    MppFrame frameRet = nullptr;

    ret = mpp_buffer_get(buffGrp_, &pktBuf, jpegSize);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_buffer_get pkt failed: " << ret << std::endl;
        return false;
    }

    memcpy(mpp_buffer_get_ptr(pktBuf), jpegData, jpegSize);

    ret = mpp_packet_init_with_buffer(&packet, pktBuf);
    if (ret != MPP_OK) {
        std::cerr << "RockchipJpegDecoder: mpp_packet_init_with_buffer failed: " << ret << std::endl;
        mpp_buffer_put(pktBuf);
        return false;
    }

    /* use the MppFrame with prealloced buffer and do not release */
    MppMeta meta = mpp_packet_get_meta(packet);
    if (meta) {
        mpp_meta_set_frame(meta, KEY_OUTPUT_FRAME, frame_);
    }

    ret = mpi_->decode_put_packet(ctx_, packet);
    if (ret) {
        std::cerr << "RockchipJpegDecoder: mpp decode put packet failed: " << ret << std::endl;
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pktBuf);
        return false;
    }

    ret = mpi_->decode_get_frame(ctx_, &frameRet);
    if (ret || !frameRet) {
        std::cerr << "RockchipJpegDecoder: mpp decode get frame failed: " << ret << std::endl;
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pktBuf);
        return false;
    }

    if (frameRet != frame_) {
        std::cerr << "RockchipJpegDecoder: mismatch frame " << frameRet << " -> " << frame_ << std::endl;
    }

    mpp_packet_deinit(&packet);
    mpp_buffer_put(pktBuf);

    MppBuffer buffer = mpp_frame_get_buffer(frameRet);
    if (!buffer) {
        std::cerr << "RockchipJpegDecoder: mpp_frame_get_buffer returned null" << std::endl;
        return false;
    }

    uint8_t* data = reinterpret_cast<uint8_t*>(mpp_buffer_get_ptr(buffer));
    if (!data) {
        std::cerr << "RockchipJpegDecoder: mpp_buffer_get_ptr returned null" << std::endl;
        return false;
    }

    int frameWidth  = static_cast<int>(mpp_frame_get_width(frameRet));
    int frameHeight = static_cast<int>(mpp_frame_get_height(frameRet));
    int horStride   = static_cast<int>(mpp_frame_get_hor_stride(frameRet));
    int verStride   = static_cast<int>(mpp_frame_get_ver_stride(frameRet));
    MppFrameFormat fmt = mpp_frame_get_fmt(frameRet);

    if (fmt == MPP_FMT_YUV420P) {
        copyYuv420pToI420(data, horStride, i420Out, frameWidth, frameHeight);
    } else {
        std::cerr << "RockchipJpegDecoder: unexpected output format: " << fmt << ", expected MPP_FMT_YUV420P" << std::endl;
        return false;
    }
    
    return true;
}

void RockchipJpegDecoder::close() {
    if (frame_) {
        mpp_frame_deinit(&frame_);
        frame_ = nullptr;
    }
    if (frmBuf_) {
        mpp_buffer_put(frmBuf_);
        frmBuf_ = nullptr;
    }
    if (buffGrp_) {
        mpp_buffer_group_put(buffGrp_);
        buffGrp_ = nullptr;
    }
    if (ctx_) {
        mpi_->reset(ctx_);
        mpp_destroy(ctx_);
        ctx_ = nullptr;
        mpi_ = nullptr;
    }
    initialized_ = false;
}

#endif // __linux__
