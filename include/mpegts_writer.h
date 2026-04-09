#ifndef MPEGTS_WRITER_H
#define MPEGTS_WRITER_H

#include <string>
#include <vector>
#include <mutex>
#include <cstdint>
#include <cstddef>
#include <memory>

#include "video_writer.h"
#include "buffered_storage.h"
#include "aac_encoder.h"

class MpegTsWriter : public VideoWriter {
public:
    MpegTsWriter();
    ~MpegTsWriter() override;

    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) override;
    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
              int audioSampleRate, int audioChannels,
              const std::vector<uint8_t>& audioAsc);
    void close() override;
    void writeFrame(const H264Encoder::EncodedFrame& frame) override;
    void setRecording(bool recording) override;
    bool isRecording() const override { return recording_; }
    bool isOpened() const override { return storage_ && storage_->isOpen(); }

    // Audio track support
    void addAudioTrack(int sampleRate, int channels,
                       const std::vector<uint8_t>& asc) override;
    void writeAudioFrame(const AACFrame& frame) override;

private:
    void writeTsPacket(const uint8_t* data, size_t size, uint16_t pid, bool payloadStart);
    void writePesPacket(const uint8_t* nalData, size_t nalSize, int64_t pts, int64_t dts, bool keyframe);
    void writePat();
    void writePmt();
    void writeSection(const uint8_t* data, size_t size, uint16_t pid, bool payloadStart);
    void crc32(const uint8_t* data, size_t len, uint8_t out[4]);

    // Audio TS/PES packet writing
    void writeAudioPesPacket(const uint8_t* data, size_t size, int64_t pts);

    void mediaWrite(const uint8_t* data, size_t len);

    static const size_t TS_PACKET_SIZE = 188;
    static const size_t MAX_PAYLOAD_SIZE = 184;
    static const uint16_t PAT_PID = 0x0000;
    static const uint16_t PMT_PID = 0x1000;
    static const uint16_t VIDEO_PID = 0x1001;
    static const uint16_t AUDIO_PID = 0x1002;

    std::unique_ptr<BufferedStorageDevice> storage_;
    int width_ = 0;
    int height_ = 0;
    int fps_ = 0;
    bool recording_ = false;
    bool initialized_ = false;
    uint16_t continuityCounter_[8192] = {};
    int64_t videoPtsOffset_ = 0;
    int framesSincePatPmt_ = 0;  // frames elapsed since last PAT/PMT write

    // Audio support
    int audioSampleRate_ = 0;
    int audioChannels_ = 0;
    bool audioInitialized_ = false;
    std::vector<uint8_t> audioAsc_;
    std::atomic<int64_t> audioFrameCount_{0};  // frame counter for PTS derivation

    std::mutex mutex_;
};

#endif // MPEGTS_WRITER_H
