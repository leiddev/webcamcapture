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

    audioProfileTypes_ = parseProfile(audioAsc_);

    audioSampleRateIdx_ = sampleRateToIdx(audioSampleRate_);
    if (-1 == audioSampleRateIdx_) {
        std::cerr << "AacWriter: Invalid audio sample rate: " << audioSampleRate_ << std::endl;
        return false;
    }

    int sampleRateIdx = parseSampleRateIdx(audioAsc_);
    if ((-1 != sampleRateIdx) && (sampleRateIdx != audioSampleRateIdx_)) {
        std::cerr << "AacWriter: Invalid audio sample rate index: " << sampleRateIdx << " != " << audioSampleRateIdx_ << std::endl;
        return false;
    }

    int channels = parseChannels(audioAsc_);
    if ((-1 != channels) && (channels != audioChannels_)) {
        std::cerr << "AacWriter: Invalid audio channels: " << channels << " != " << audioChannels_ << std::endl;
        return false;
    }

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

int AacWriter::writeVideoFrame(const EncodedFrame& /*frame*/) {
    return 0;
}

int AacWriter::parseSampleRateIdx(const std::vector<uint8_t>& asc) const {
    if (asc.empty()) return -1;
    return ((asc[0] << 1) & 0x0F) | ((asc[1] >> 7) & 0x01);
}

int AacWriter::parseChannels(const std::vector<uint8_t>& asc) const {
    if (asc.size() < 2) return -1;
    return (asc[1] >> 3) & 0x0F;
}

int AacWriter::parseProfile(const std::vector<uint8_t>& asc) const {
    if (asc.empty()) return 1; // AAC Low Complexity(LC) Profile
    return ((asc[0] >> 3) & 0x1F) - 1;
}

int AacWriter::sampleRateToIdx(int sampleRate) const {
    switch (sampleRate) {
        case 96000: return 0;
        case 88200: return 1;
        case 64000: return 2;
        case 48000: return 3;
        case 44100: return 4;
        case 32000: return 5;
        case 24000: return 6;
        case 22050: return 7;
        case 16000: return 8;
        case 12000: return 9;
        case 11025: return 10;
        case 8000: return 11;
        case 7350: return 12;
        default: return -1;
    }
}

void AacWriter::writeAdtsHeader(uint8_t header[7], uint16_t aacFrameSize,
                                 int profile, int sampleRateIdx, int channels) {
    uint16_t frameLength = aacFrameSize + 7;

    header[0] = 0xFF;
    header[1] = 0xF1;
    header[2] = ((profile & 0x03) << 6) | ((sampleRateIdx & 0x0F) << 2) | ((channels >> 2) & 0x01);
    header[3] = ((channels & 0x03) << 6) | ((frameLength >> 11) & 0x03);
    header[4] = (frameLength >> 3) & 0xFF;
    header[5] = ((frameLength & 0x07) << 5) | 0x1F;
    header[6] = 0xFC;
}

int AacWriter::writeAudioFrame(const EncodedFrame& frame) {
    if (!initialized_ || !recording_ || !isOpened()) return -1;
    if (frame.data == nullptr || frame.size == 0) return 0;

    if (frame.size < 7) return 0;

    uint8_t* data = frame.data;
    size_t size = frame.size;

    if (!(data[0] == 0xFF && (data[1] & 0xF0) == 0xF0)) {
        std::cerr << "AacWriter: Invalid ADTS header" << std::endl;
        return 0;
    }

    uint32_t adtsFrameLength = ((static_cast<uint32_t>(data[3]) & 0x03) << 11) |
                               (static_cast<uint32_t>(data[4]) << 3) |
                               ((static_cast<uint32_t>(data[5]) >> 5) & 0x07);

    uint32_t aacPayloadSize = adtsFrameLength >= 7 ? adtsFrameLength - 7 : 0;
    if (aacPayloadSize == 0 || adtsFrameLength > size) return 0;

    uint16_t aacPayloadSize16 = static_cast<uint16_t>(aacPayloadSize);

    std::lock_guard<std::mutex> lock(mutex_);

    uint8_t adtsHeader[7];
    writeAdtsHeader(adtsHeader,
                    aacPayloadSize16,
                    audioProfileTypes_,
                    audioSampleRateIdx_,
                    audioChannels_);

    int ret;
    ret = (int)storage_->write(adtsHeader, 7);
    if (ret > 0) {
        ret = (int)storage_->write(data + 7, static_cast<int64_t>(aacPayloadSize));
    }
    return ret;
}

void AacWriter::setRecording(bool recording) {
    recording_ = recording;
}
