#include "aac_writer.h"
#include <iostream>
#include <cstring>
#include <algorithm>

AacWriter::AacWriter()
    : recording_(false), initialized_(false) {
}

AacWriter::~AacWriter() {
    close();
}

bool AacWriter::init(const std::string& filename, int width, int height, int fps,
                     const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    (void)width; (void)height; (void)fps; (void)sps; (void)pps;
    std::cerr << "AacWriter: init() called without audio parameters" << std::endl;
    return false;
}

bool AacWriter::init(const std::string& filename, int width, int height, int fps,
                     const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                     int audioSampleRate, int audioChannels,
                     const std::vector<uint8_t>& audioAsc) {
    (void)width; (void)height; (void)fps; (void)sps; (void)pps;

    if (initialized_) {
        std::cerr << "AacWriter: Already initialized" << std::endl;
        return false;
    }

    if (audioSampleRate <= 0 || audioChannels <= 0 || audioAsc.empty()) {
        std::cerr << "AacWriter: Invalid audio parameters" << std::endl;
        return false;
    }

    storage_ = std::make_unique<BufferedStorageDevice>();
    if (!storage_->open(filename.c_str(), true, false)) {
        std::cerr << "AacWriter: Failed to open storage: " << filename << std::endl;
        storage_.reset();
        return false;
    }

    audioSampleRate_ = audioSampleRate;
    audioChannels_ = audioChannels;
    audioAsc_ = audioAsc;

    recording_ = true;
    initialized_ = true;

    std::cout << "AacWriter: Created AAC file: " << filename
              << " (" << audioSampleRate << "Hz, " << audioChannels << "ch)" << std::endl;

    return true;
}

void AacWriter::close() {
    if (!initialized_) {
        return;
    }

    recording_ = false;

    if (storage_) {
        storage_->close();
        storage_.reset();
    }

    initialized_ = false;
    std::cout << "AacWriter: Closed" << std::endl;
}

void AacWriter::writeVideoFrame(const EncodedFrame& /*frame*/) {
}

int AacWriter::parseSampleRateIdx(const std::vector<uint8_t>& asc) const {
    if (asc.empty()) return 3;
    return (asc[0] >> 2) & 0x0F;
}

int AacWriter::parseChannels(const std::vector<uint8_t>& asc) const {
    if (asc.size() < 2) return 1;
    return (asc[1] >> 3) & 0x0F;
}

int AacWriter::parseProfile(const std::vector<uint8_t>& asc) const {
    if (asc.empty()) return 2;
    return ((asc[0] >> 6) & 0x03) + 1;
}

void AacWriter::writeAdtsHeader(uint8_t header[7], uint16_t aacFrameSize,
                                 int profile, int sampleRateIdx, int channels) {
    uint16_t frameLength = aacFrameSize + 7;

    header[0] = 0xFF;
    header[1] = 0xF1;
    header[2] = (profile << 6) | (sampleRateIdx << 2) | ((channels >> 2) & 0x03);
    header[3] = ((channels & 0x03) << 6) | ((frameLength >> 11) & 0x03);
    header[4] = (frameLength >> 3) & 0xFF;
    header[5] = ((frameLength & 0x07) << 5) | 0x1F;
    header[6] = 0xFC;
}

void AacWriter::writeAudioFrame(const EncodedFrame& frame) {
    if (!initialized_ || !recording_ || !isOpened()) return;
    if (frame.data == nullptr || frame.size == 0) return;

    if (frame.size < 7) return;

    uint8_t* data = frame.data;
    size_t size = frame.size;

    if (!(data[0] == 0xFF && (data[1] & 0xF0) == 0xF0)) {
        return;
    }

    uint32_t adtsFrameLength = ((static_cast<uint32_t>(data[3]) & 0x03) << 11) |
                                (static_cast<uint32_t>(data[4]) << 3) |
                                ((static_cast<uint32_t>(data[5]) >> 5) & 0x07);

    uint32_t aacPayloadSize = adtsFrameLength >= 7 ? adtsFrameLength - 7 : 0;
    if (aacPayloadSize == 0 || adtsFrameLength > size) return;

    uint16_t aacPayloadSize16 = static_cast<uint16_t>(aacPayloadSize);

    std::lock_guard<std::mutex> lock(mutex_);

    uint8_t adtsHeader[7];
    writeAdtsHeader(adtsHeader, aacPayloadSize16,
                    parseProfile(audioAsc_),
                    parseSampleRateIdx(audioAsc_),
                    parseChannels(audioAsc_));

    storage_->write(adtsHeader, 7);
    storage_->write(data + 7, static_cast<int64_t>(aacPayloadSize));
}

void AacWriter::setRecording(bool recording) {
    recording_ = recording;
}
