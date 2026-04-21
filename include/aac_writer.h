#ifndef AAC_WRITER_H
#define AAC_WRITER_H

#include <string>
#include <vector>
#include <mutex>
#include <cstdint>
#include <memory>

#include "video_writer.h"
#include "buffered_storage.h"

class AacWriter : public VideoWriter {
public:
    AacWriter();
    ~AacWriter() override;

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
    bool isOpened() const override { return storage_ && storage_->isOpen(); }

private:
    void writeAdtsHeader(uint8_t header[7], uint16_t aacFrameSize,
                         int profile, int sampleRateIdx, int channels);
    int parseSampleRateIdx(const std::vector<uint8_t>& asc) const;
    int parseChannels(const std::vector<uint8_t>& asc) const;
    int parseProfile(const std::vector<uint8_t>& asc) const;
    int sampleRateToIdx(int sampleRate) const;

    std::unique_ptr<BufferedStorageDevice> storage_;
    int audioProfileTypes_ = 0;
    int audioSampleRateIdx_ = 0;
    int audioSampleRate_ = 0;
    int audioChannels_ = 0;
    std::vector<uint8_t> audioAsc_;
    bool recording_ = false;
    bool initialized_ = false;
    std::mutex mutex_;
};

#endif // AAC_WRITER_H
