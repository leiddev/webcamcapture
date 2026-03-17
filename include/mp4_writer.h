#ifndef MP4_WRITER_H
#define MP4_WRITER_H

#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <queue>
#include <vector>
#include <cstdint>

#include "h264_encoder.h"

class Mp4Writer {
public:
    Mp4Writer();
    ~Mp4Writer();

    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps);
    void close();

    void writeFrame(const H264Encoder::EncodedFrame& frame);
    void setRecording(bool recording);
    bool isRecording() const { return recording_; }

    bool isOpened() const { return mp4File_ != nullptr; }

private:
    void* mp4File_;
    uint32_t videoTrack_;

    int width_;
    int height_;
    int fps_;
    uint32_t timeScale_;
    uint32_t sampleDuration_;

    bool recording_;
    bool initialized_;

    std::mutex mutex_;
};

#endif // MP4_WRITER_H
