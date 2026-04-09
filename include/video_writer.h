#ifndef VIDEO_WRITER_H
#define VIDEO_WRITER_H

#include <string>
#include <vector>
#include <cstdint>

#include "h264_encoder.h"

// Forward declaration to avoid circular dependency
struct AACFrame;

class VideoWriter {
public:
    virtual ~VideoWriter() {}
    virtual bool init(const std::string& filename, int width, int height, int fps,
                      const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) = 0;
    virtual bool init(const std::string& filename, int width, int height, int fps,
                      const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                      int audioSampleRate, int audioChannels, const std::vector<uint8_t>& audioAsc) = 0;
    virtual void close() = 0;
    virtual void writeFrame(const H264Encoder::EncodedFrame& frame) = 0;
    virtual void setRecording(bool recording) = 0;
    virtual bool isRecording() const = 0;
    virtual bool isOpened() const = 0;

    // Audio track support (optional)
    virtual void addAudioTrack(int sampleRate, int channels,
                              const std::vector<uint8_t>& asc) {}
    virtual void writeAudioFrame(const AACFrame& frame) {}
};

#endif // VIDEO_WRITER_H
