#include "video_writer.h"
#include "mp4_writer.h"
#include "mp4v2/mp4v2.h"

#include <iostream>
#include <cstring>
#include <cstdio>

MP4IOCallbacks makeMp4Callbacks(IStorageDevice* dev);

Mp4Writer::Mp4Writer()
    : mp4File_(nullptr), videoTrack_(0), audioTrack_(0),
      width_(0), height_(0), fps_(0), timeScale_(90000), sampleDuration_(0),
      audioSampleRate_(0), audioChannels_(0), audioTimeScale_(0), audioSampleDuration_(0),
      recording_(false), initialized_(false), audioInitialized_(false) {
}

Mp4Writer::~Mp4Writer() {
    close();
}

bool Mp4Writer::init(const std::string& filename, int width, int height, int fps,
                     const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    return init(filename, width, height, fps, sps, pps, 0, 0, {});
}

bool Mp4Writer::init(const std::string& filename, int width, int height, int fps,
                     const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                     int audioSampleRate, int audioChannels,
                     const std::vector<uint8_t>& audioAsc) {
    if (initialized_) {
        std::cerr << "Mp4Writer: Already initialized" << std::endl;
        return false;
    }

    width_ = width;
    height_ = height;
    fps_ = fps;

    timeScale_ = 90000;
    sampleDuration_ = timeScale_ / fps;

    storage_ = std::make_unique<BufferedStorageDevice>();
    if (!storage_->open(filename.c_str(), true, false)) {
        std::cerr << "Mp4Writer: Failed to open storage: " << filename << std::endl;
        storage_.reset();
        return false;
    }

    MP4IOCallbacks callbacks = makeMp4Callbacks(storage_.get());
    mp4File_ = MP4CreateCallbacks(&callbacks, storage_.get(), 0);
    if (mp4File_ == MP4_INVALID_FILE_HANDLE) {
        std::cerr << "Mp4Writer: Failed to create MP4 file: " << filename << std::endl;
        mp4File_ = nullptr;
        if (storage_) { storage_->close(); storage_.reset(); }
        return false;
    }

    uint8_t AVCProfileIndication = sps.size() >= 4 ? sps[1] : 77;
    uint8_t profile_compat = sps.size() >= 5 ? sps[2] : 0;
    uint8_t AVCLevelIndication = sps.size() >= 6 ? sps[3] : 31;

    videoTrack_ = MP4AddH264VideoTrack(
        mp4File_, timeScale_, sampleDuration_,
        width_, height_,
        AVCProfileIndication, profile_compat, AVCLevelIndication, 2);
    if (videoTrack_ == MP4_INVALID_TRACK_ID) {
        std::cerr << "Mp4Writer: Failed to add H.264 video track" << std::endl;
        MP4Close(mp4File_, 0);
        mp4File_ = nullptr;
        if (storage_) { storage_->close(); storage_.reset(); }
        return false;
    }

    if (!sps.empty()) {
        MP4AddH264SequenceParameterSet(mp4File_, videoTrack_, sps.data(), static_cast<uint16_t>(sps.size()));
    }
    if (!pps.empty()) {
        MP4AddH264PictureParameterSet(mp4File_, videoTrack_, pps.data(), static_cast<uint16_t>(pps.size()));
    }

    if (audioSampleRate > 0 && audioChannels > 0) {
        audioSampleRate_ = audioSampleRate;
        audioChannels_ = audioChannels;
        audioAsc_ = audioAsc;
        audioTimeScale_ = static_cast<uint32_t>(audioSampleRate);
        audioSampleDuration_ = 1024;

        audioTrack_ = MP4AddAudioTrack(mp4File_, audioTimeScale_, audioSampleDuration_, 0);
        if (audioTrack_ == MP4_INVALID_TRACK_ID) {
            std::cerr << "Mp4Writer: Failed to add audio track" << std::endl;
        } else {
            if (!audioAsc.empty()) {
                MP4SetTrackESConfiguration(mp4File_, audioTrack_, audioAsc.data(), static_cast<uint32_t>(audioAsc.size()));
            }
            audioInitialized_ = true;
        }
    }

    recording_ = true;
    initialized_ = true;

    std::cout << "Mp4Writer: Created MP4 file: " << filename
              << " (" << width << "x" << height << "@" << fps << ")";
    if (audioInitialized_) {
        std::cout << " [audio: " << audioSampleRate << "Hz, " << audioChannels << "ch]";
    }
    std::cout << std::endl;

    return true;
}

void Mp4Writer::close() {
    if (!initialized_) {
        return;
    }

    recording_ = false;

    if (mp4File_ != nullptr && mp4File_ != MP4_INVALID_FILE_HANDLE) {
        // Enter MOOV phase: flush body buffer and prepare for in-memory MOOV writes
        storage_->enterMoovPhase();

        MP4Close(mp4File_, 0);
        mp4File_ = nullptr;

        // MOOV data is fully buffered in memory; write it out in one sequential operation
        storage_->exitMoovPhase();
    }

    if (storage_) {
        storage_->close();
        storage_.reset();
    }

    initialized_ = false;
    std::cout << "Mp4Writer: Closed" << std::endl;
}

void Mp4Writer::writeFrame(const H264Encoder::EncodedFrame& frame) {
    if (!initialized_ || !recording_ || mp4File_ == nullptr) {
        return;
    }

    if (frame.data == nullptr || frame.size < 4) {
        return;
    }

    // H.264 NAL units typically start with start code 0x00 0x00 0x00 0x01 or 0x00 0x00 0x01
    // MP4 requires NAL unit content (without start code) prefixed with 3-byte length field
    // MP4AddH264VideoTrack was configured with 2 as sampleLenFieldSizeMinusOne
    // So we can write NAL data directly, the library will add length field automatically

    // Find and skip start code
    uint8_t* data = frame.data;
    size_t size = frame.size;
    size_t offset = 0;

    // Check for 4-byte big-endian length prefix (used by some encoders)
    const unsigned lenField = (data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
    if (size - 4 == lenField) { // first 4 bytes are length prefix (big-endian), followed by NAL data.
        // 4 bytes length prefix, mp4v2 need 3 bytes, drop first byte
        offset = 1;
    } else if ((0x00000001 == lenField)) { // first 4 bytes are start code 0x00 0x00 0x00 0x01 prefix
        // Just replace the start code with size of the NALU(without 4 - byte start code) in big endian.
        data[0] = static_cast<uint8_t>((size - 4) >> 24);
        data[1] = static_cast<uint8_t>((size - 4) >> 16);
        data[2] = static_cast<uint8_t>((size - 4) >> 8);
        data[3] = static_cast<uint8_t>(size - 4);
        offset = 1; // mp4v2 need 3 bytes, drop first byte
    } else if (0x00000100 == (lenField & 0xffffff00)) { // first 3 bytes are start code 0x00 0x00 0x01 prefix
        // Just replace the start code with size of the NALU(without 3 - byte start code) in big endian.
        data[0] = static_cast<uint8_t>((size - 4) >> 16);
        data[1] = static_cast<uint8_t>((size - 4) >> 8);
        data[2] = static_cast<uint8_t>(size - 4);
        offset = 0; // mp4v2 need this 3 bytes
    } else {
        std::cerr << "Mp4Writer: Length field or start code not found! pts: " << frame.pts << std::endl;
        return;
    }

    size_t nalSize = size - offset;
    if (nalSize == 0) {
        return;
    }

    // Calculate PTS and DTS (convert to timescale)
    MP4Duration pts = frame.pts * timeScale_ / fps_;
    MP4Duration dts = frame.dts * timeScale_ / fps_;

    // Write sample
    // Note: isSyncSample = true indicates keyframe (I-frame)
    std::lock_guard<std::mutex> lock(mutex_);
    bool result = MP4WriteSample(
        mp4File_,
        videoTrack_,
        data + offset,
        static_cast<uint32_t>(nalSize),
        sampleDuration_,  // duration
        0,                 // renderingOffset
        frame.keyframe    // isSyncSample
    );

    if (!result) {
        std::cerr << "Mp4Writer: Failed to write sample" << std::endl;
    }
}

void Mp4Writer::setRecording(bool recording) {
    recording_ = recording;
}

void Mp4Writer::addAudioTrack(int sampleRate, int channels, const std::vector<uint8_t>& asc) {
    if (!initialized_ || !mp4File_ || audioInitialized_) return;

    audioSampleRate_ = sampleRate;
    audioChannels_ = channels;
    audioAsc_ = asc;
    audioTimeScale_ = static_cast<uint32_t>(sampleRate);
    audioSampleDuration_ = 1024;  // AAC-LC always 1024 samples per frame

    audioTrack_ = MP4AddAudioTrack(mp4File_, audioTimeScale_, audioSampleDuration_, 0);
    if (audioTrack_ == MP4_INVALID_TRACK_ID) {
        std::cerr << "Mp4Writer: Failed to add audio track" << std::endl;
        return;
    }

    // Set audio track specific info (ESDS)
    if (!asc.empty()) {
        MP4SetTrackESConfiguration(mp4File_, audioTrack_, asc.data(), static_cast<uint32_t>(asc.size()));
    }

    audioInitialized_ = true;
    std::cout << "Mp4Writer: Audio track added: " << sampleRate << "Hz, "
              << channels << " ch" << std::endl;
}

void Mp4Writer::writeAudioFrame(const AACFrame& frame) {
    if (!initialized_ || !recording_ || !mp4File_ || !audioInitialized_) return;
    if (frame.data == nullptr || frame.size == 0) return;

    // Skip ADTS header if present (7 bytes: syncword + header)
    uint8_t* data = frame.data;
    size_t size = frame.size;
    size_t offset = 0;

    // Check for ADTS header: 0xFF at start (sync word)
    if (size >= 7 && data[0] == 0xFF && (data[1] & 0xF0) == 0xF0) {
        // ADTS header present - skip 7 bytes
        offset = 7;
        size -= 7;
    }

    if (size == 0) return;

    // Calculate PTS: frame.pts is in milliseconds
    MP4Duration pts = static_cast<MP4Duration>(frame.pts);

    std::lock_guard<std::mutex> lock(mutex_);
    bool result = MP4WriteSample(
        mp4File_,
        audioTrack_,
        data + offset,
        static_cast<uint32_t>(size),
        audioSampleDuration_,
        0,
        false  // AAC samples are not sync samples
    );

    if (!result) {
        std::cerr << "Mp4Writer: Failed to write audio sample" << std::endl;
    }
}


static int64_t cb_size(void* handle) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    return dev->size();
}

static int cb_seek(void* handle, int64_t pos) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    return dev->seek(pos, SEEK_SET) < 0 ? -1 : 0;
}

static int cb_read(void* handle, void* buf, int64_t max, int64_t* nin) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    *nin = dev->read(buf, max);
    return (*nin < 0) ? -1 : 0;
}

static int cb_write(void* handle, const void* buf, int64_t size, int64_t* nout) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    *nout = dev->write(buf, size);
    return (*nout < 0) ? -1 : 0;
}

static int cb_truncate(void* handle, int64_t size) {
    auto* dev = static_cast<IStorageDevice*>(handle);
    return dev->truncate(size) ? 0 : -1;
}

MP4IOCallbacks makeMp4Callbacks(IStorageDevice* dev) {
    MP4IOCallbacks callbacks = { 0 };
    callbacks.size = cb_size;
    callbacks.seek = cb_seek;
    callbacks.read = cb_read;
    callbacks.write = cb_write;
    callbacks.truncate = cb_truncate;
    return callbacks;
}
