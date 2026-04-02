#ifndef H264_ENCODER_FACTORY_H
#define H264_ENCODER_FACTORY_H

#include <memory>

enum class EncoderType { X264, ROCKCHIP_MPP };

class H264Encoder;

class H264EncoderFactory {
public:
    static std::unique_ptr<H264Encoder> create(EncoderType type);
};

#endif // H264_ENCODER_FACTORY_H
