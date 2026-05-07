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
        std::cerr << "mpp_create failed: " << ret << std::endl;
        return false;
    }

    ret = mpp_init(ctx_, MPP_CTX_DEC, MPP_VIDEO_CodingMJPEG);
    if (ret != MPP_OK) {
        std::cerr << "mpp_init failed: " << ret << std::endl;
        return false;
    }

    MppDecCfg cfg = nullptr;
    mpp_dec_cfg_init(&cfg);
    mpp_dec_cfg_set_u32(cfg, "base:out_fmt", format_);
    ret = mpi_->control(ctx_, MPP_DEC_SET_CFG, cfg);
    mpp_dec_cfg_deinit(cfg);

    if (ret != MPP_OK) {
        std::cerr << "MPP_DEC_SET_CFG failed: " << ret << std::endl;
        return false;
    }

    if (MPP_FRAME_FMT_IS_YUV(format_) || MPP_FRAME_FMT_IS_RGB(format_)) {
        ret = mpi_->control(ctx_, MPP_DEC_SET_OUTPUT_FORMAT, &format_);
        if (ret != MPP_OK) {
            std::cerr << "Failed to set output format " << format_ << std::endl;
            return false;
        }
    }

    ret = mpp_buffer_group_get_internal(&pkt_grp_, MPP_BUFFER_TYPE_ION);
    if (ret != MPP_OK) {
        std::cerr << "mpp_buffer_group_get_internal pkt failed: " << ret << std::endl;
        return false;
    }

    ret = mpp_buffer_group_get_internal(&frm_grp_, MPP_BUFFER_TYPE_ION);
    if (ret != MPP_OK) {
        std::cerr << "mpp_buffer_group_get_internal frm failed: " << ret << std::endl;
        return false;
    }

    initialized_ = true;
    return true;
}

void RockchipJpegDecoder::copyYuv420pToI420(const uint8_t* yuv420p, int stride,
                                             uint8_t* i420Out,
                                             int width, int height) {
    const uint8_t* yPlane = yuv420p;
    const uint8_t* uPlane = yuv420p + stride * verStride_;
    const uint8_t* vPlane = uPlane + (stride * verStride_ / 4);

    uint8_t* outY = i420Out;
    uint8_t* outU = i420Out + width_ * height_;
    uint8_t* outV = outU + (width_ * height_ / 4);

    copy_plane(outY, width_, yPlane, stride, width_, height_);

    int uvHeight = (height_ + 1) / 2;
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
    MppTask task = nullptr;
    MppBuffer pkt_buf = nullptr;
    MppBuffer frm_buf = nullptr;
    MppPacket packet = nullptr;
    MppFrame frame = nullptr;
    MppFrame frameRet = nullptr;
    size_t frame_size = horStride_ * verStride_ * 2;

    ret = mpp_buffer_get(pkt_grp_, &pkt_buf, jpegSize);
    if (ret != MPP_OK) {
        std::cerr << "mpp_buffer_get pkt failed: " << ret << std::endl;
        return false;
    }

    memcpy(mpp_buffer_get_ptr(pkt_buf), jpegData, jpegSize);

    ret = mpp_packet_init_with_buffer(&packet, pkt_buf);
    if (ret != MPP_OK) {
        std::cerr << "mpp_packet_init_with_buffer failed: " << ret << std::endl;
        mpp_buffer_put(pkt_buf);
        return false;
    }
    mpp_packet_set_length(packet, jpegSize);

    ret = mpp_buffer_get(frm_grp_, &frm_buf, frame_size);
    if (ret != MPP_OK) {
        std::cerr << "mpp_buffer_get frm failed: " << ret << std::endl;
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        return false;
    }

    ret = mpp_frame_init(&frame);
    if (ret != MPP_OK) {
        std::cerr << "mpp_frame_init failed: " << ret << std::endl;
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        mpp_buffer_put(frm_buf);
        return false;
    }
    mpp_frame_set_width(frame, width_);
    mpp_frame_set_height(frame, height_);
    mpp_frame_set_hor_stride(frame, horStride_);
    mpp_frame_set_ver_stride(frame, verStride_);
    mpp_frame_set_fmt(frame, format_);
    mpp_frame_set_buffer(frame, frm_buf);

    ret = mpi_->poll(ctx_, MPP_PORT_INPUT, MPP_POLL_BLOCK);
    if (ret != MPP_OK) {
        std::cerr << "poll input failed: " << ret << std::endl;
        mpp_frame_deinit(&frame);
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        mpp_buffer_put(frm_buf);
        return false;
    }

    ret = mpi_->dequeue(ctx_, MPP_PORT_INPUT, &task);
    if (ret != MPP_OK || !task) {
        std::cerr << "dequeue input failed: " << ret << std::endl;
        mpp_frame_deinit(&frame);
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        mpp_buffer_put(frm_buf);
        return false;
    }

    mpp_task_meta_set_packet(task, KEY_INPUT_PACKET, packet);
    mpp_task_meta_set_frame(task, KEY_OUTPUT_FRAME, frame);

    ret = mpi_->enqueue(ctx_, MPP_PORT_INPUT, task);
    if (ret != MPP_OK) {
        std::cerr << "enqueue input failed: " << ret << std::endl;
        mpp_frame_deinit(&frame);
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        mpp_buffer_put(frm_buf);
        return false;
    }

    ret = mpi_->poll(ctx_, MPP_PORT_OUTPUT, MPP_POLL_BLOCK);
    if (ret != MPP_OK) {
        std::cerr << "poll output failed: " << ret << std::endl;
        mpp_frame_deinit(&frame);
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        mpp_buffer_put(frm_buf);
        return false;
    }

    ret = mpi_->dequeue(ctx_, MPP_PORT_OUTPUT, &task);
    if (ret != MPP_OK || !task) {
        std::cerr << "dequeue output failed: " << ret << std::endl;
        mpp_frame_deinit(&frame);
        mpp_packet_deinit(&packet);
        mpp_buffer_put(pkt_buf);
        mpp_buffer_put(frm_buf);
        return false;
    }
    
    mpp_task_meta_get_frame(task, KEY_OUTPUT_FRAME, &frameRet);

    ret = mpi_->enqueue(ctx_, MPP_PORT_OUTPUT, task);
    if (ret != MPP_OK) {
        std::cerr << "enqueue output failed: " << ret << std::endl;
    }

    mpp_frame_deinit(&frame);
    mpp_packet_deinit(&packet);
    mpp_buffer_put(pkt_buf);
    mpp_buffer_put(frm_buf);

    MppBuffer buffer = mpp_frame_get_buffer(frameRet);
    if (!buffer) {
        std::cerr << "mpp_frame_get_buffer returned null" << std::endl;
        return false;
    }

    uint8_t* data = reinterpret_cast<uint8_t*>(mpp_buffer_get_ptr(buffer));
    if (!data) {
        std::cerr << "mpp_buffer_get_ptr returned null" << std::endl;
        return false;
    }

    int frameWidth  = static_cast<int>(mpp_frame_get_width(frameRet));
    int frameHeight = static_cast<int>(mpp_frame_get_height(frameRet));
    int stride      = static_cast<int>(mpp_frame_get_hor_stride(frameRet));
    MppFrameFormat fmt = mpp_frame_get_fmt(frameRet);

    if (fmt == MPP_FMT_YUV420P) {
        copyYuv420pToI420(data, stride, i420Out, frameWidth, frameHeight);
    } else {
        std::cerr << "Unexpected output format: " << fmt << ", expected MPP_FMT_YUV420P" << std::endl;
        return false;
    }
    
    return true;
}

void RockchipJpegDecoder::close() {
    if (pkt_grp_) {
        mpp_buffer_group_put(pkt_grp_);
    }
    if (frm_grp_) {
        mpp_buffer_group_put(frm_grp_);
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
