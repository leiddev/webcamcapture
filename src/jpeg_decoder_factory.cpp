#include "jpeg_decoder_factory.h"
#include "libyuv_jpeg_decoder.h"
#ifdef __linux__
#include "rockchip_jpeg_decoder.h"
#endif
#include <memory>

std::unique_ptr<JpegDecoder> JpegDecoderFactory::create(JpegDecoderType type) {
    switch (type) {
        case JpegDecoderType::LIBYUV:
            return std::make_unique<LibyuvJpegDecoder>();
#ifdef __linux__
        case JpegDecoderType::ROCKCHIP_MPP:
            return std::make_unique<RockchipJpegDecoder>();
#endif
        default:
            return nullptr;
    }
}
