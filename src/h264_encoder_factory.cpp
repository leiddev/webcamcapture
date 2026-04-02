#include "h264_encoder_factory.h"
#include "x264_encoder.h"
#ifdef __linux__
#include "rockchip_encoder.h"
#endif
#include <memory>

std::unique_ptr<H264Encoder> H264EncoderFactory::create(EncoderType type) {
    switch (type) {
        case EncoderType::X264:
            return std::make_unique<X264Encoder>();
#ifdef __linux__
        case EncoderType::ROCKCHIP_MPP:
            return std::make_unique<RockchipEncoder>();
#endif
        default:
            return nullptr;
    }
}
