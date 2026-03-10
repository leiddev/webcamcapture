#include "h264_encoder.h"

#include <cstring>
#include <iostream>

#define USE_ZERO_COPY

H264Encoder::H264Encoder()
    : encoder_(nullptr), width_(0), height_(0), fps_(30), bitrate_(2000000),
      initialized_(false), frameCount_(0), forceKeyFrame_(false) {
    x264_picture_init(&picIn_);
    x264_picture_init(&picOut_);
    x264_param_default(&param_);
}

H264Encoder::~H264Encoder() {
    close();
}

bool H264Encoder::init(int width, int height, int fps, int bitrate) {
    width_ = width;
    height_ = height;
    fps_ = fps;
    bitrate_ = bitrate;

    x264_param_default(&param_);
    if (x264_param_default_preset(&param_, "fast", "zerolatency") < 0) {
      std::cerr << "x264_param_default_preset failed" << std::endl;
      return false;
    }

    param_.i_threads = X264_SYNC_LOOKAHEAD_AUTO;

    param_.i_width = width;
    param_.i_height = height;
    param_.i_csp = X264_CSP_I420;

    param_.i_fps_num = fps;
    param_.i_fps_den = 1;

    param_.rc.i_rc_method = X264_RC_ABR;
    param_.rc.i_vbv_max_bitrate = static_cast<unsigned int>(bitrate / 1000);
    param_.rc.i_vbv_buffer_size = static_cast<unsigned int>(bitrate / 1000 * 3);
    param_.rc.i_bitrate = static_cast<unsigned int>(bitrate / 1000);

    param_.i_keyint_max = fps * 4;
    param_.i_keyint_min = fps * 2;
    param_.i_frame_total = 0;

    // Output AVCC format (with 4-byte length prefix) for DiscreteFramer.
    // Each NAL will be extracted individually without start codes.
    param_.b_annexb = 0;

    param_.i_bframe = 0;
    param_.b_open_gop = 0;
    param_.i_bframe_pyramid = 0;
    param_.i_bframe_adaptive = X264_B_ADAPT_FAST;

    param_.i_threads = 1;
    param_.i_slice_count = 1;
    param_.b_repeat_headers = 1;

    param_.i_log_level = X264_LOG_WARNING;

    if (x264_param_apply_profile(&param_, "baseline") < 0) {
      std::cerr << "x264_param_apply_profile failed" << std::endl;
      return false;
    }

    encoder_ = x264_encoder_open(&param_);
    if (!encoder_) {
        std::cerr << "x264_encoder_open failed" << std::endl;
        return false;
    }

#ifdef USE_ZERO_COPY
    x264_picture_init(&picIn_);
    picIn_.img.i_csp = X264_CSP_I420;
#else
    x264_picture_alloc(&picIn_, X264_CSP_I420, width, height);
#endif
    
    initialized_ = true;
    frameCount_ = 0;

    x264_nal_t* nals = nullptr;
    int nalCount = 0;
    int result = x264_encoder_headers(encoder_, &nals, &nalCount);
    if (result < 0) {
        std::cerr << "x264_encoder_headers failed" << std::endl;
        return false;
    }

    if (!extractSPS_PPS(nals, nalCount)) {
        std::cerr << "Failed to extract SPS/PPS" << std::endl;
    }

    return true;
}

void H264Encoder::close() {
    if (encoder_) {
        x264_encoder_close(encoder_);
        encoder_ = nullptr;
    }
    if (initialized_) {
#ifdef USE_ZERO_COPY
        memset(&picIn_, 0, sizeof(picIn_));
#else
        x264_picture_clean(&picIn_);
#endif
        initialized_ = false;
    }
}

bool H264Encoder::extractSPS_PPS(x264_nal_t* nals, int nalCount) {
    for (int i = 0; i < nalCount; ++i) {
        if (nals[i].i_type == NAL_SPS) {
            sps_.resize(nals[i].i_payload);
            memcpy(sps_.data(), nals[i].p_payload, nals[i].i_payload);
        } else if (nals[i].i_type == NAL_PPS) {
            pps_.resize(nals[i].i_payload);
            memcpy(pps_.data(), nals[i].p_payload, nals[i].i_payload);
        }
    }
    return !sps_.empty() && !pps_.empty();
}

H264Encoder::EncodedFrame H264Encoder::encode(const uint8_t* i420Data) {
    EncodedFrame frame;

    if (!initialized_ || !encoder_ || !i420Data) {
        return frame;
    }

#ifdef USE_ZERO_COPY
    // Y plane
    picIn_.img.plane[0] = const_cast<uint8_t*>(i420Data);
    // U plane (I420: plane 1)
    picIn_.img.plane[1] = const_cast<uint8_t*>(i420Data + width_ * height_);
    // V plane (I420: plane 2)
    picIn_.img.plane[2] = const_cast<uint8_t*>(i420Data + width_ * height_ * 5 / 4);
#else    
    // Y plane
    memcpy(picIn_.img.plane[0], i420Data, width_ * height_);
    // U plane (I420: plane 1)
    memcpy(picIn_.img.plane[1], i420Data + width_ * height_, width_ * height_ / 4);
    // V plane (I420: plane 2)
    memcpy(picIn_.img.plane[2], i420Data + width_ * height_ * 5 / 4, width_ * height_ / 4);
#endif

    picIn_.img.i_stride[0] = width_;
    picIn_.img.i_stride[1] = width_ / 2;
    picIn_.img.i_stride[2] = width_ / 2;

    if (forceKeyFrame_) {
        picIn_.i_type = X264_TYPE_IDR;
        forceKeyFrame_ = false;
    } else {
        picIn_.i_type = X264_TYPE_AUTO;
    }

    picIn_.i_pts = frameCount_++;

    x264_nal_t* nals = nullptr;
    int nalCount = 0;
    int result = x264_encoder_encode(encoder_, &nals, &nalCount, &picIn_, &picOut_);

    if (result < 0) {
        std::cerr << "x264_encoder_encode failed" << std::endl;
        return frame;
    }

    if (nalCount == 0) {
        return frame;
    }

    size_t totalSize = 0;
    for (int i = 0; i < nalCount; ++i) {
        totalSize += nals[i].i_payload;
    }

    uint8_t* outputBuffer = new uint8_t[totalSize];
    size_t offset = 0;
    bool isKeyframe = false;

    for (int i = 0; i < nalCount; ++i) {
        if (nals[i].i_type == NAL_SLICE_IDR || nals[i].i_type == NAL_SPS || nals[i].i_type == NAL_PPS) {
            isKeyframe = true;
        }
        memcpy(outputBuffer + offset, nals[i].p_payload, nals[i].i_payload);
        offset += nals[i].i_payload;
    }

    frame.data = outputBuffer;
    frame.size = totalSize;
    frame.keyframe = isKeyframe;
    frame.pts = picOut_.i_pts;
    frame.dts = picOut_.i_dts;

    return frame;
}

std::vector<H264Encoder::EncodedFrame> H264Encoder::encodeNals(const uint8_t* i420Data) {
    std::vector<EncodedFrame> frames;

    if (!initialized_ || !encoder_ || !i420Data) {
        return frames;
    }

#ifdef USE_ZERO_COPY
    picIn_.img.plane[0] = const_cast<uint8_t*>(i420Data);
    picIn_.img.plane[1] = const_cast<uint8_t*>(i420Data + width_ * height_);
    picIn_.img.plane[2] = const_cast<uint8_t*>(i420Data + width_ * height_ * 5 / 4);
#else
    memcpy(picIn_.img.plane[0], i420Data, width_ * height_);
    memcpy(picIn_.img.plane[1], i420Data + width_ * height_, width_ * height_ / 4);
    memcpy(picIn_.img.plane[2], i420Data + width_ * height_ * 5 / 4, width_ * height_ / 4);
#endif

    picIn_.img.i_stride[0] = width_;
    picIn_.img.i_stride[1] = width_ / 2;
    picIn_.img.i_stride[2] = width_ / 2;

    if (forceKeyFrame_) {
        picIn_.i_type = X264_TYPE_IDR;
        forceKeyFrame_ = false;
    } else {
        picIn_.i_type = X264_TYPE_AUTO;
    }

    picIn_.i_pts = frameCount_++;

    x264_nal_t* nals = nullptr;
    int nalCount = 0;
    int result = x264_encoder_encode(encoder_, &nals, &nalCount, &picIn_, &picOut_);

    if (result < 0 || nalCount == 0) {
        return frames;
    }

    bool isKeyframe = false;
    for (int i = 0; i < nalCount; ++i) {
        if (nals[i].i_type == NAL_SLICE_IDR || nals[i].i_type == NAL_SPS || nals[i].i_type == NAL_PPS) {
            isKeyframe = true;
        }
    }

    // AVCC format: first 4 bytes are length prefix (big-endian), followed by NAL data.
    // DiscreteFramer expects bare NAL unit without any prefix.
    // Skip the 4-byte length prefix.
    for (int i = 0; i < nalCount; ++i) {
        if (nals[i].i_payload <= 4) {
            continue;  // Skip malformed NALs
        }

        EncodedFrame frame;
        frame.size = static_cast<size_t>(nals[i].i_payload - 4);
        frame.data = new uint8_t[frame.size];
        memcpy(frame.data, nals[i].p_payload + 4, frame.size);

        frame.keyframe = isKeyframe;
        frame.pts = picOut_.i_pts;
        frame.dts = picOut_.i_dts;

        frames.push_back(std::move(frame));
    }

    return frames;
}

void H264Encoder::release(EncodedFrame& frame) {
    if (frame.data) {
        delete[] frame.data;
        frame.data = nullptr;
    }
    frame.size = 0;
}

void H264Encoder::forceKeyFrame() {
    forceKeyFrame_ = true;
}
