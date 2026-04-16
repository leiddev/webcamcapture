#ifndef MP4_WRITER_H
#define MP4_WRITER_H

#include <memory>
#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <queue>
#include <vector>
#include <cstdint>

#include "encoded_frame.h"
#include "video_writer.h"
#include "buffered_storage.h"

class Mp4Writer : public VideoWriter {
public:
    Mp4Writer();
    ~Mp4Writer();

    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) override;
    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
              int audioSampleRate, int audioChannels,
              const std::vector<uint8_t>& audioAsc) override;
    void close() override;

    void writeVideoFrame(const EncodedFrame& frame) override;
    void writeAudioFrame(const EncodedFrame& frame) override;

    void setRecording(bool recording) override;
    bool isRecording() const override { return recording_; }

    bool isOpened() const override { return mp4File_ != nullptr; }

private:
    void* mp4File_;
    uint32_t videoTrack_;
    uint32_t audioTrack_;

    int width_;
    int height_;
    int fps_;
    uint32_t timeScale_;
    uint32_t sampleDuration_;
    uint64_t lastPts_;

    // Audio track info
    int audioSampleRate_;
    int audioChannels_;
    int audioTimeScale_;
    int audioSampleDuration_;
    std::vector<uint8_t> audioAsc_;

    bool recording_;
    bool initialized_;
    bool audioInitialized_;

    std::mutex mutex_;
    std::unique_ptr<BufferedStorageDevice> storage_;
};

#endif // MP4_WRITER_H
