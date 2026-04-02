#ifdef __linux__

#include "rockchip_encoder.h"

#include "rk_mpi.h"
#include "rk_venc_cfg.h"
#include "rk_venc_cmd.h"
#include "mpp_frame.h"
#include "mpp_buffer.h"
#include "mpp_packet.h"
#include "mpp_meta.h"

#include <iostream>
#include <cstring>

#define MPP_ALIGN(x, a)   (((x) + (a) - 1) & ~((a) - 1))

RockchipEncoder::RockchipEncoder()
    : ctx_(nullptr), mpi_(nullptr), cfg_(nullptr), bufGrp_(nullptr),
      frmBuf_(nullptr), pktBuf_(nullptr), hdrPkt_(nullptr),
      width_(0), height_(0), fps_(30), bitrate_(2000000),
      frameCount_(0), forceKeyFrame_(false), initialized_(false) {}

RockchipEncoder::~RockchipEncoder() {
    close();
}

bool RockchipEncoder::init(int width, int height, int fps, int bitrate) {
    width_ = width;
    height_ = height;
    fps_ = fps;
    bitrate_ = bitrate;

    auto ret = mpp_create(&ctx_, reinterpret_cast<MppApi**>(&mpi_));
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: mpp_create failed (" << ret << ")" << std::endl;
        return false;
    }

    ret = mpp_init(ctx_, MPP_CTX_ENC, MPP_VIDEO_CodingAVC);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: mpp_init failed (" << ret << ")" << std::endl;
        return false;
    }

    // Buffer group - DRM allocator for hardware zero-copy
    ret = mpp_buffer_group_get_internal(&bufGrp_,
        MPP_BUFFER_TYPE_DRM | MPP_BUFFER_FLAGS_CACHABLE);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: buf_group get failed (" << ret << ")" << std::endl;
        return false;
    }

    // Calculate buffer sizes
    // I420: Y plane (16-byte aligned) + U plane + V plane
    size_t yStride   = MPP_ALIGN(width_, 16);
    size_t cStride   = MPP_ALIGN(width_, 16) / 2;
    size_t ySize     = yStride * MPP_ALIGN(height_, 16);
    size_t cSize     = cStride * MPP_ALIGN(height_, 16) / 2;
    size_t frmSize   = ySize + cSize * 2;
    // Output packet buffer estimated by upper bound of single frame; YUV420SP uses 1.5x pixel bytes
    size_t pktSize  = MPP_ALIGN(width_, 64) * MPP_ALIGN(width_, 64) * 3  / 2;

    ret = mpp_buffer_get(bufGrp_, &frmBuf_, frmSize);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: frame buffer alloc failed (" << ret << ")" << std::endl;
        return false;
    }

    ret = mpp_buffer_get(bufGrp_, &pktBuf_, pktSize);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: packet buffer alloc failed (" << ret << ")" << std::endl;
        return false;
    }

    // Init MppPacket for SPS/PPS header extraction
    mpp_packet_init_with_buffer(&hdrPkt_, pktBuf_);

    // Configure encoder via key-value API
    mpp_enc_cfg_init(&cfg_);

    mpp_enc_cfg_set_s32(cfg_, "prep:width",       width_);
    mpp_enc_cfg_set_s32(cfg_, "prep:height",     height_);
    mpp_enc_cfg_set_s32(cfg_, "prep:format",      MPP_FMT_YUV420P); // I420
    mpp_enc_cfg_set_s32(cfg_, "prep:hor_stride",  yStride);
    mpp_enc_cfg_set_s32(cfg_, "prep:ver_stride",  MPP_ALIGN(height_, 16));

    mpp_enc_cfg_set_s32(cfg_, "rc:mode",          MPP_ENC_RC_MODE_CBR);
    mpp_enc_cfg_set_s32(cfg_, "rc:bps_target",    bitrate_);
    mpp_enc_cfg_set_s32(cfg_, "rc:bps_max",       bitrate_ * 3 / 2);
    mpp_enc_cfg_set_s32(cfg_, "rc:bps_min",       bitrate_ / 2);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_in_num",    fps_);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_in_denom",    1);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_out_num",  fps_);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_out_denom",   1);
    mpp_enc_cfg_set_s32(cfg_, "rc:gop",           fps_ * 2);  // IDR every 2 seconds

    mpp_enc_cfg_set_s32(cfg_, "h264:profile",     100); // High
    mpp_enc_cfg_set_s32(cfg_, "h264:level",       40);  // 4.1
    mpp_enc_cfg_set_s32(cfg_, "h264:cabac_en",   1);
    mpp_enc_cfg_set_s32(cfg_, "h264:stream_type", 0);   // Annex-B

    mpp_enc_cfg_set_s32(cfg_, "split:mode",     MPP_ENC_SPLIT_NONE); // No slice is split
    mpp_enc_cfg_set_s32(cfg_, "split:arg",      0);
    mpp_enc_cfg_set_s32(cfg_, "split:out",      0);

    auto mpi = static_cast<MppApi*>(mpi_);
    ret = mpi->control(ctx_, MPP_ENC_SET_CFG, cfg_);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: set cfg failed (" << ret << ")" << std::endl;
        return false;
    }

    MppEncHeaderMode header_mode = MPP_ENC_HEADER_MODE_EACH_IDR;
    ret = mpi->control(ctx_, MPP_ENC_SET_HEADER_MODE, &header_mode);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: set header mode failed (" << ret << ")" << std::endl;
        return false;
    }

    // Extract SPS/PPS via MPP_ENC_GET_HDR_SYNC
    mpp_packet_set_length(hdrPkt_, 0);
    ret = mpi->control(ctx_, MPP_ENC_GET_HDR_SYNC, hdrPkt_);
    if (ret != MPP_OK) {
        std::cerr << "RockchipEncoder: get header failed (" << ret << ")" << std::endl;
        return false;
    }

    void* hdrPtr  = mpp_packet_get_pos(hdrPkt_);
    size_t hdrLen = mpp_packet_get_length(hdrPkt_);
    if (hdrLen > 0) {
        extractSPSPPS(static_cast<uint8_t*>(hdrPtr), hdrLen);
    }

    initialized_ = true;
    return true;
}

void RockchipEncoder::close() {
    if (ctx_) {
        mpp_destroy(ctx_);
        ctx_ = nullptr;
    }
    if (cfg_) {
        mpp_enc_cfg_deinit(cfg_);
        cfg_ = nullptr;
    }
    if (hdrPkt_) {
        mpp_packet_deinit(&hdrPkt_);
        hdrPkt_ = nullptr;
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
    sps_.clear();
    pps_.clear();
    initialized_ = false;
}

H264Encoder::EncodedFrame RockchipEncoder::encode(const uint8_t* i420Data) {
    EncodedFrame frame;
    if (!initialized_ || !i420Data) {
        return frame;
    }

    // Copy I420 into hardware buffer
    // I420: Y (width*height) + U (width*height/4) + V (width*height/4)
    uint8_t* buf = static_cast<uint8_t*>(mpp_buffer_get_ptr(frmBuf_));

    size_t yRowBytes = static_cast<size_t>(width_);
    size_t cRowBytes = static_cast<size_t>(width_) / 2;
    size_t ySize    = yRowBytes * static_cast<size_t>(height_);
    size_t cSize    = ySize / 4;

    // Y plane
    for (int r = 0; r < height_; ++r) {
        memcpy(buf + static_cast<size_t>(r) * yRowBytes,
               i420Data + static_cast<size_t>(r) * yRowBytes,
               yRowBytes);
    }
    // U plane
    const uint8_t* uSrc = i420Data + ySize;
    for (int r = 0; r < height_ / 2; ++r) {
        memcpy(buf + ySize + static_cast<size_t>(r) * cRowBytes,
               uSrc + static_cast<size_t>(r) * cRowBytes,
               cRowBytes);
    }
    // V plane
    const uint8_t* vSrc = i420Data + ySize + cSize;
    for (int r = 0; r < height_ / 2; ++r) {
        memcpy(buf + ySize + cSize + static_cast<size_t>(r) * cRowBytes,
               vSrc + static_cast<size_t>(r) * cRowBytes,
               cRowBytes);
    }

    mpp_buffer_sync_begin(frmBuf_);

    // Build MppFrame and BIND the buffer to it
    MppFrame frm = nullptr;
    mpp_frame_init(&frm);
    mpp_frame_set_width(frm, static_cast<RK_U32>(width_));
    mpp_frame_set_height(frm, static_cast<RK_U32>(height_));
    mpp_frame_set_hor_stride(frm, MPP_ALIGN(width_, 16));
    mpp_frame_set_ver_stride(frm, MPP_ALIGN(height_, 16));
    mpp_frame_set_fmt(frm, MPP_FMT_YUV420P);
    mpp_frame_set_pts(frm, frameCount_);
    mpp_frame_set_buffer(frm, frmBuf_);

    // Inject packet into encoder via frame metadata (matches mpi_enc_test flow)
    MppMeta meta = mpp_frame_get_meta(frm);
    MppPacket pkt = nullptr;
    mpp_packet_init_with_buffer(&pkt, pktBuf_);
    mpp_packet_set_length(pkt, 0);
    mpp_meta_set_packet(meta, KEY_OUTPUT_PACKET, pkt);

    auto mpi = static_cast<MppApi*>(mpi_);
    mpi->encode_put_frame(ctx_, frm);
    mpp_frame_deinit(&frm);

    // encode_get_packet retrieves the same packet object registered above
    mpi->encode_get_packet(ctx_, &pkt);
    if (!pkt) {
        mpp_packet_deinit(&pkt);
        mpp_buffer_sync_end(frmBuf_);
        return frame;
    }

    uint8_t* data    = static_cast<uint8_t*>(mpp_packet_get_pos(pkt));
    size_t   size    = mpp_packet_get_length(pkt);
    RK_S64   pts     = mpp_packet_get_pts(pkt);
    RK_S64   dts     = mpp_packet_get_dts(pkt);
    RK_S32   isIntra = 0;
    if (mpp_packet_has_meta(pkt)) {
        MppMeta outMeta = mpp_packet_get_meta(pkt);
        mpp_meta_get_s32(outMeta, KEY_OUTPUT_INTRA, &isIntra);
    }
    bool keyframe = (isIntra != 0);

    // Deep-copy into EncodedFrame
    if (size > 0) {
        frame.data = new uint8_t[size];
        memcpy(frame.data, data, size);
        frame.size     = size;
        frame.keyframe = keyframe;
        frame.pts      = pts;
        frame.dts      = dts;
    }
    mpp_buffer_sync_end(frmBuf_);
    mpp_packet_deinit(&pkt);
    frameCount_++;
    
    return frame;
}

std::vector<H264Encoder::EncodedFrame> RockchipEncoder::encodeNals(const uint8_t* i420Data) {
    // RockchipEncoder outputs a single EncodedFrame per encode() call.
    // For consistency with the interface, we wrap it in a single-element vector.
    std::vector<EncodedFrame> frames;
    EncodedFrame f = encode(i420Data);
    if (!f.empty()) {
        frames.push_back(std::move(f));
    }
    return frames;
}

void RockchipEncoder::forceKeyFrame() {
    if (!initialized_ || !mpi_) {
        return;
    }
    forceKeyFrame_ = true;
    auto mpi = static_cast<MppApi*>(mpi_);
    mpi->control(ctx_, MPP_ENC_SET_IDR_FRAME, nullptr);
}

void RockchipEncoder::extractSPSPPS(const uint8_t* data, size_t len) {
    // Scan for Annex-B start codes (00 00 00 01 or 00 00 01)
    size_t pos = 0;
    while (pos < len - 4 &&
           !(data[pos] == 0 && data[pos + 1] == 0 &&
             (data[pos + 2] == 1 || (data[pos + 2] == 0 && data[pos + 3] == 1)))) {
        ++pos;
    }
    if (pos >= len - 4) {
        return;
    }

    size_t spsStart = pos;
    pos += 4;  // skip first start code

    // Find second start code
    while (pos < len - 4 &&
           !(data[pos] == 0 && data[pos + 1] == 0 &&
             (data[pos + 2] == 1 || (data[pos + 2] == 0 && data[pos + 3] == 1)))) {
        ++pos;
    }

    sps_ = std::vector<uint8_t>(data + spsStart, data + pos);
    pps_ = std::vector<uint8_t>(data + pos, data + len);
}

#endif // __linux__
