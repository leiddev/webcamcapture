#include "scale_converter.h"

std::unique_ptr<ScaleConverter> createScaleConverter(ScaleConverterType type) {
    switch (type) {
        case ScaleConverterType::Rga:
        case ScaleConverterType::Auto: {
            auto rga = std::make_unique<RgaScaleConverter>();
            if (rga->isAvailable()) {
                return rga;
            }
            if (type == ScaleConverterType::Rga) {
                return rga;
            }
            return std::make_unique<LibyuvScaleConverter>();
        }
        case ScaleConverterType::Libyuv:
        default:
            return std::make_unique<LibyuvScaleConverter>();
    }
}
