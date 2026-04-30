// AAC encoder interface
// Defines AACEncoder abstract base class
#ifndef AAC_ENCODER_H
#define AAC_ENCODER_H

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "encoded_frame.h"

// AACEncoder: abstract encoder base
class AACEncoder {
public:
    virtual ~AACEncoder() {}

    virtual bool init(int sampleRate, int channels, int bitrate = 128000, int frameSize = 1024) = 0;
    virtual void close() = 0;
    virtual EncodedFrame encode(const int16_t* pcmData, int samples, int64_t timestampUs = 0) = 0;

    // AudioSpecificConfig bytes for RTSP SDP
    virtual std::vector<uint8_t> getAudioSpecificConfig() const = 0;

    virtual int getSampleRate() const = 0;
    virtual int getChannels() const = 0;
    virtual int getFrameSize() const = 0;  // samples per encoded frame
    virtual bool isOpened() const = 0;
};

// Factory function declared in aac_encoder.h
std::unique_ptr<AACEncoder> createAACEncoder();

#endif  // AAC_ENCODER_H
