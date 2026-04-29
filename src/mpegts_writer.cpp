/**
 * @file mpegts_writer.cpp
 * @brief MPEG-TS (MPEG Transport Stream) file writer implementation
 *
 * This file implements the MpegTsWriter class for writing H.264/AVC video data
 * into the MPEG-TS format. MPEG-TS is a container format widely used for
 * digital broadcasting and streaming applications.
 *
 * Key features:
 * - Writes standard 188-byte TS packets with proper sync bytes
 * - Generates and periodically inserts PAT (Program Association Table) and
 *   PMT (Program Map Table) for program structure
 * - Encapsulates video ES (Elementary Stream) into PES (Packetized Elementary
 *   Stream) packets with proper PTS/DTS timestamps
 * - Supports variable resolution and frame rate configuration
 *
 * Transport Stream structure:
 * - TS header (4 bytes): sync, transport error indicator, payload unit start,
 *   transport priority, PID, scrambling control, adaptation field control,
 *   continuity counter
 * - PAT: Maps program numbers to PMT PIDs (PID = 0x0000)
 * - PMT: Describes elementary streams for each program
 * - Video PES: Contains encoded video access units with timing info
 */
#include "mpegts_writer.h"
#include <iostream>
#include <cstring>
#include <algorithm>

// MPEG-TS packet and payload constants
static constexpr size_t TS_PACKET_SIZE = 188;         // Standard TS packet size (188 bytes)
static constexpr size_t MAX_PAYLOAD_SIZE = 184;       // Maximum PES payload size

// Program Association Table and Program Map Table PIDs
static constexpr uint16_t PAT_PID = 0x0000;           // PAT PID (always 0x0000)
static constexpr uint16_t PMT_PID = 0x1000;           // PMT PID (user-configurable)

// Video elementary stream PID
static constexpr uint16_t VIDEO_PID = 0x1001;         // Video stream PID

// Audio elementary stream PID
static constexpr uint16_t AUDIO_PID = 0x1002;         // Audio stream PID

MpegTsWriter::MpegTsWriter()
    : width_(0), height_(0), fps_(0),
      recording_(false), initialized_(false), videoPtsOffset_(0),
      framesSincePatPmt_(0) {
    memset(continuityCounter_, 0, sizeof(continuityCounter_));
}

MpegTsWriter::~MpegTsWriter() {
    close();
}

bool MpegTsWriter::init(const std::string& filename, int width, int height, int fps,
                        const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    return init(filename, width, height, fps, sps, pps, 0, 0, {});
}

bool MpegTsWriter::init(const std::string& filename, int width, int height, int fps,
                        const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                        int audioSampleRate, int audioChannels,
                        const std::vector<uint8_t>& audioAsc) {
    if (initialized_) {
        std::cerr << "MpegTsWriter: Already initialized" << std::endl;
        return false;
    }

    storage_ = std::make_unique<BufferedStorageDevice>();
    if (!storage_->open(filename.c_str(), true, false)) {
        std::cerr << "MpegTsWriter: Failed to open storage: " << filename << std::endl;
        storage_.reset();
        return false;
    }

    width_ = width;
    height_ = height;
    fps_ = fps;

    // Initialize audio before writing PMT so the first PMT already includes audio stream
    if (audioSampleRate > 0 && audioChannels > 0) {
        audioSampleRate_ = audioSampleRate;
        audioChannels_ = audioChannels;
        audioAsc_ = audioAsc;
        audioInitialized_ = true;
    }

    if (writePat() < 0) {
        std::cerr << "MpegTsWriter: Failed to write PAT: " << filename << std::endl;
        storage_.reset();
        return false;
    }

    if (writePmt() < 0) {
        std::cerr << "MpegTsWriter: Failed to write PMT: " << filename << std::endl;
        storage_.reset();
        return false;
    }

    recording_ = true;
    initialized_ = true;

    std::cout << "MpegTsWriter: Created MPEG-TS file: " << filename
              << " (" << width << "x" << height << "@" << fps << ")";
    if (audioInitialized_) {
        std::cout << " [audio: " << audioSampleRate << "Hz, " << audioChannels << "ch]";
    }
    std::cout << std::endl;

    return true;
}

void MpegTsWriter::close() {
    if (!initialized_) {
        return;
    }

    recording_ = false;

    if (storage_) {
        storage_->close();
        storage_.reset();
    }

    initialized_ = false;
    std::cout << "MpegTsWriter: Closed" << std::endl;
}

int MpegTsWriter::writeVideoFrame(const EncodedFrame& frame) {
    if (!initialized_ || !recording_ || !isOpened()) {
        return -1;
    }

    if (frame.data == nullptr || frame.size < 4) {
        return 0;
    }

    uint8_t* data = frame.data;
    size_t size = frame.size;
    size_t offset = 0;

    // Check for 4-byte start code 0x00 0x00 0x00 0x01 or 0x00 0x00 0x01 prefix (needed by MPEG-TS)
    uint32_t lenField = (static_cast<uint32_t>(data[0]) << 24) |
        (static_cast<uint32_t>(data[1]) << 16) |
        (static_cast<uint32_t>(data[2]) << 8) |
        static_cast<uint32_t>(data[3]);
    if ((0x00000001 == lenField) || (0x00000100 == (lenField & 0xffffff00))) {
        // 4 or 3 bytes length prefix, MPEG-TS need this.
    } else if (size - 4 == lenField) { // first 4 bytes are length prefix (big-endian), followed by NAL data.
        // Just replace the the NALU size with start code 0x00 0x00 0x00 0x01.
        data[0] = 0x00;
        data[1] = 0x00;
        data[2] = 0x00;
        data[3] = 0x01;
    } else {
        std::cerr << "MpegTsWriter: Length field or start code not found! pts: " << frame.pts << std::endl;
        return 0;
    }

    size_t nalSize = size - offset;
    if (nalSize == 0) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    // Repeat PAT/PMT periodically to aid seeking and mid-stream entry.
    // Re-inject before every keyframe so a player can quickly lock on to PSI.
    // Otherwise, inject roughly once per second (fps_ frames).
    const int interval = fps_ > 0 ? fps_ : 25;
    bool shouldRepeatPatPmt = (frame.keyframe || (framesSincePatPmt_ >= interval));
    if (shouldRepeatPatPmt) {
        writePat();
        writePmt();
        framesSincePatPmt_ = 0;
    } else {
        ++framesSincePatPmt_;
    }

    int ret = writePesPacket(data + offset, nalSize, frame.pts, frame.dts, frame.keyframe);
    return ret;
}

void MpegTsWriter::setRecording(bool recording) {
    recording_ = recording;
}

int MpegTsWriter::writeAudioFrame(const EncodedFrame& frame) {
    if (!initialized_ || !recording_ || !isOpened() || !audioInitialized_) return -1;
    if (frame.data == nullptr || frame.size == 0) return 0;

    // Check ADTS header
    // The ADTS frame_length (bits 31-21 of bytes[3-4], big-endian) = 7 + payload_size.
    uint8_t* data = frame.data;
    size_t size = frame.size;
    size_t offset = 0;
    if (size >= 7 && data[0] == 0xFF && (data[1] & 0xF0) == 0xF0) {
        // Extract actual AAC payload size from ADTS header.
        // ADTS frame_length = ((data[3] & 0x03) << 11) | (data[4] << 3) | ((data[5] >> 5) & 0x07)
        // This includes the 7-byte ADTS header itself.
        uint32_t adtsFrameLength = ((static_cast<uint32_t>(data[3]) & 0x03) << 11) |
                                   (static_cast<uint32_t>(data[4]) << 3) |
                                   ((static_cast<uint32_t>(data[5]) >> 5) & 0x07);
        // Use the minimum of ADTS frame length and the buffer size.
        uint32_t aacPayloadSize = std::min(static_cast<uint32_t>(size), adtsFrameLength);
        if (aacPayloadSize > 7) {
            if (aacPayloadSize != size) {
                return 0;
            }
        } else {
            return 0;
        }
    }

    if (size == 0) return 0;

    std::lock_guard<std::mutex> lock(mutex_);

    int ret = writeAudioPesPacket(data + offset, size, frame.pts);
    return ret;
}

int MpegTsWriter::writeAudioPesPacket(const uint8_t* data, size_t size, int64_t pts) {
    // PTS in 90kHz units
    int64_t pts90k = (pts * 90LL) & 0x1FFFFFFFFLL;

    // Build PES header (14 bytes, MPEG-2 style with PTS only).
    // PES_packet_length (bytes 4-5) counts ONLY bytes after byte 5
    uint8_t pesHeader[14];
    uint16_t pesPacketLength = static_cast<uint16_t>(8 + size);
    pesHeader[0] = 0x00;
    pesHeader[1] = 0x00;
    pesHeader[2] = 0x01;
    pesHeader[3] = 0xC0;                                       // audio stream ID (0xC0 + stream_id_extension, MPEG audio)
    pesHeader[4] = static_cast<uint8_t>((pesPacketLength >> 8) & 0xFF);
    pesHeader[5] = static_cast<uint8_t>(pesPacketLength & 0xFF);
    pesHeader[6] = 0x80;                                       // MPEG-2 PES
    pesHeader[7] = 0x80;                                       // PTS only (0b11000000)
    pesHeader[8] = 0x05;                                       // PES_header_data_length = 5

    // PTS encoding (ISO-13818-1, section 2.4.3.7)
    pesHeader[9]  = (0x02 << 4) | ((pts90k >> 29) & 0x0E) | 0x01;
    pesHeader[10] = (pts90k >> 22) & 0xFF;
    pesHeader[11] = ((pts90k >> 14) & 0xFE) | 0x01;
    pesHeader[12] = (pts90k >> 7) & 0xFF;
    pesHeader[13] = ((pts90k << 1) & 0xFE) | 0x01;

    // Write PES packet as TS packets (184-byte payloads)

    // --- Split across 188-byte TS packets ---
    // Rule: all intermediate TS packets get AFC=0x10 (payload only).
    // The LAST TS packet gets AFC=0x30 + stuffing to fill exactly 188 bytes.
    size_t pesOffset = 0;
    size_t offset = 0;
    size_t writeTotal = 0;

    while (pesOffset < 14 || offset < size) {
        bool first = (pesOffset == 0 && offset == 0);
        size_t pesHeaderLeft = 14 - pesOffset;
        size_t dataLeft = size - offset;
        size_t pesRemain = pesHeaderLeft + dataLeft;
        size_t payloadSpace184 = MAX_PAYLOAD_SIZE;  // 184
        size_t hdrBytes = 4;
        size_t afcLen = 0;
        uint8_t afc = 0x10;  // payload only

        if (pesRemain <= payloadSpace184 - 2) {
            size_t afcOverhead = 2;  // length(1) + flags(1)
            size_t stuffingNeeded = TS_PACKET_SIZE - hdrBytes - afcOverhead - pesRemain;
            afcLen = afcOverhead + stuffingNeeded;
            afc = 0x30;  // adaptation_field + payload
            hdrBytes += afcLen;
        }
        else if (pesRemain == payloadSpace184 - 1) {
            size_t afcOverhead = 2;  // length(1) + flags(1)
            size_t stuffingNeeded = 2;
            afcLen = afcOverhead + stuffingNeeded;
            afc = 0x30;  // adaptation_field + payload
            hdrBytes += afcLen;
        }
        else if (pesRemain == payloadSpace184) {
            afcLen = 0;
            afc = 0x10;  // payload only
            hdrBytes += afcLen;
        }

        uint8_t packet[TS_PACKET_SIZE];
        memset(packet, 0xFF, TS_PACKET_SIZE);

        packet[0] = 0x47;
        packet[1] = (first ? 0x40 : 0x00) | ((AUDIO_PID >> 8) & 0x1F);
        packet[2] = AUDIO_PID & 0xFF;
        packet[3] = afc | (continuityCounter_[AUDIO_PID] & 0x0F);
        continuityCounter_[AUDIO_PID] = (continuityCounter_[AUDIO_PID] + 1) & 0x0F;

        size_t payloadStart = hdrBytes;

        // Build adaptation field (only on last packet when stuffing is needed)
        if (afcLen > 0) {
            packet[4] = static_cast<uint8_t>(afcLen - 1);
            size_t afcDataPos = 5;
            packet[afcDataPos++] = 0x00;  // flags: no PCR needed for audio
            if (afcDataPos < 4 + afcLen) {
                memset(packet + afcDataPos, 0xFF, 4 + afcLen - afcDataPos);
            }
            payloadStart = 4 + afcLen;
        }

        size_t copySpace = TS_PACKET_SIZE - payloadStart;
        size_t written = 0;

        // Copy PES header
        if (pesOffset < 14) {
            size_t hdrLeft = 14 - pesOffset;
            size_t hdrCopy = std::min(hdrLeft, copySpace);
            memcpy(packet + payloadStart + written, pesHeader + pesOffset, hdrCopy);
            pesOffset += hdrCopy;
            written += hdrCopy;
        }

        // Copy audio payload data
        if (offset < size && written < copySpace) {
            size_t dataLeft = size - offset;
            size_t dataCopy = std::min(dataLeft, copySpace - written);
            memcpy(packet + payloadStart + written, data + offset, dataCopy);
            offset += dataCopy;
            written += dataCopy;
        }

        int ret = mediaWrite(packet, TS_PACKET_SIZE);
        if (ret > 0) {
            writeTotal += ret;
        }
        else {
            return ret;
        }
    }

    return static_cast<int>(writeTotal);
}

int MpegTsWriter::writePat() {
    // PSI section structure:
    //   table_id(8) = 0x00
    //   section_syntax_indicator(1) = 1
    //   '0'(1)
    //   reserved(2)
    //   section_length(12) = 0x00D (13 bytes after this field to CRC)
    //   transport_stream_id(16) = 0x0001
    //   reserved(2)
    //   version_number(5) = 1
    //   current_next_indicator(1) = 1
    //   section_number(8) = 0x00
    //   last_section_number(8) = 0x00
    //   program_number(16) = 0x0001  (PAT describes program 1)
    //   reserved(3)
    //   program_map_PID(13) = PMT_PID (0x1000)
    //   CRC_32(32)
    //
    // Total: 8 bytes header + 5 bytes one_program_entry + 4 CRC = 17 bytes
    // section_length field = 9 (from after section_length to CRC inclusive)

    uint8_t section[17];
    section[0] = 0x00;                                // table_id
    section[1] = 0xB0;                                // section_syntax_indicator=1, reserved=11, section_length_hi=0
    section[2] = 0x0D;                                // section_length_lo = 13
    section[3] = 0x00;                               // transport_stream_id_hi
    section[4] = 0x01;                                // transport_stream_id_lo
    section[5] = 0xC1;                                // reserved=11, version=00, current_next=1
    section[6] = 0x00;                                // section_number
    section[7] = 0x00;                                // last_section_number
    section[8] = 0x00;                                // program_number_hi
    section[9]  = 0x01;                               // program_number_lo
    section[10] = 0xE0 | ((PMT_PID >> 8) & 0x1F);   // reserved=111, program_map_PID_hi
    section[11] = PMT_PID & 0xFF;                    // program_map_PID_lo
    // bytes[12..15] = CRC (filled below)

    int ret = writeSection(section, 12, PAT_PID, true);
    return ret;
}

int MpegTsWriter::writePmt() {
    // PSI section structure:
    //   table_id(8) = 0x02
    //   section_syntax_indicator(1) = 1
    //   '0'(1)
    //   reserved(2)
    //   section_length(12) = 0x015 (21 bytes from section_length field to CRC)
    //   program_number(16) = 0x0001
    //   reserved(2)
    //   version_number(5) = 1
    //   current_next_indicator(1) = 1
    //   section_number(8) = 0x00
    //   last_section_number(8) = 0x00
    //   reserved(3)
    //   PCR_PID(13) = VIDEO_PID (0x1001)
    //   reserved(4)
    //   program_info_length(12) = 0x000
    //   -- descriptor loop follows --
    //   stream_type(8) = 0x1B (H.264)
    //   reserved(3)
    //   elementary_PID(13) = VIDEO_PID (0x1001)
    //   reserved(4)
    //   ES_info_length(12) = 0x000
    //   CRC_32(32)
    //
    // Total: section_length(2) + body(19) + CRC(4) = 25 bytes wire data
    // section_length field = 21 (from after section_length to CRC inclusive)

    uint8_t section[29];
    section[0]  = 0x02;                                // table_id
    section[1]  = 0xB0;                                 // section_syntax_indicator=1, reserved=11, section_length_hi=0
    section[2]  = 0x12;                                // section_length_lo = 18
    section[3]  = 0x00;                                // program_number_hi
    section[4]  = 0x01;                                 // program_number_lo
    section[5]  = 0xC1;                                 // reserved=11, version=00, current_next=1
    section[6]  = 0x00;                                 // section_number
    section[7]  = 0x00;                                 // last_section_number
    section[8]  = 0xE0 | ((VIDEO_PID >> 8) & 0x1F);   // reserved=111, PCR_PID_hi
    section[9]  = VIDEO_PID & 0xFF;                    // PCR_PID_lo
    section[10] = 0xF0;                                 // reserved=1111, program_info_length_hi=000
    section[11] = 0x00;                                 // program_info_length_lo = 0
    section[12] = 0x1B;                                 // stream_type = H.264
    section[13] = 0xE0 | ((VIDEO_PID >> 8) & 0x1F);   // reserved=111, elementary_PID_hi
    section[14] = VIDEO_PID & 0xFF;                    // elementary_PID_lo
    section[15] = 0xF0;                                 // reserved=1111, ES_info_length_hi=000
    section[16] = 0x00;                                 // ES_info_length_lo = 0
    // bytes[17..20] = CRC (filled below)

    size_t sectionSize = 17;
    int ret = 0;

    if (audioInitialized_) {
        size_t ascSize = audioAsc_.empty() ? 0 : audioAsc_.size();
        size_t esInfoSize = ascSize + 2;  // MPEG-4 Audio descriptor: tag(1) + length(1) + ASC

        uint8_t newSection[32];
        memcpy(newSection, section, sectionSize);

        // Audio elementary stream entry (5 bytes)
        newSection[sectionSize++] = 0x0F;                                // stream_type = AAC
        newSection[sectionSize++] = 0xE0 | ((AUDIO_PID >> 8) & 0x1F);  // reserved(111), elementary_PID_hi
        newSection[sectionSize++] = AUDIO_PID & 0xFF;                  // elementary_PID_lo
        newSection[sectionSize++] = 0xF0 | ((esInfoSize >> 8) & 0x0F); // reserved(1111), ES_info_length_hi
        newSection[sectionSize++] = static_cast<uint8_t>(esInfoSize);  // ES_info_length_lo

        // ES_info: MPEG-4 Audio descriptor containing ASC
        newSection[sectionSize++] = 0x0F;                               // descriptor_tag = MPEG-4 Audio
        newSection[sectionSize++] = static_cast<uint8_t>(ascSize);      // descriptor_length
        for (size_t i = 0; i < ascSize; ++i) {
            newSection[sectionSize++] = audioAsc_[i];
        }

        // section_length field = body(from byte 3 to last ES entry) + CRC(4)
        size_t sectionLength = sectionSize + 4 - 3;
        newSection[1] = 0xB0 | ((sectionLength >> 8) & 0x0F);
        newSection[2] = sectionLength & 0xFF;

        ret = writeSection(newSection, sectionSize, PMT_PID, true);
    } else {
        ret = writeSection(section, sectionSize, PMT_PID, true);
    }

    return ret;
}

int MpegTsWriter::writeSection(const uint8_t* data, size_t size, uint16_t pid, bool payloadStart) {
    // Build the complete PSI section on the wire:
    //   pointer_field(1) + section (size bytes) + CRC_32(4)
    // pointer_field = 0x00 (first section starts immediately)

    // section_length field in data[1..2] (after table_id) gives bytes from
    // section_length field to CRC inclusive
    size_t sectionLengthField = ((data[1] << 8) | data[2]) & 0xFFF;
    // Total wire bytes: pointer_field(1) + section_syntax(1) + section_length(2) + body(section_length-3) + CRC(4)
    size_t totalSectionBytes = 1 + sectionLengthField + 4;  // includes the CRC already

    uint8_t section[512];
    if (totalSectionBytes + 1 > sizeof(section)) return -1;

    section[0] = 0x00;  // pointer_field = 0 (no stuffing before first section)
    memcpy(section + 1, data, size);  // includes section_length field, body, but no CRC yet

    // CRC covers table_id + everything to but NOT including the CRC field itself
    // data[0..size-1] contains: table_id, section_length, body...
    // section_length tells us how many bytes from section_length to last byte before CRC
    uint8_t crc[4];
    crc32(data, size, crc);  // CRC over data[0..size-1], size already excludes CRC
    section[size + 1] = crc[0];
    section[size + 2] = crc[1];
    section[size + 3] = crc[2];
    section[size + 4] = crc[3];

    // Split into TS packets, 184 bytes payload each
    size_t wireSize = 1 + size + 4;  // pointer_field + section + CRC
    size_t offset = 0;
    while (offset < wireSize) {
        size_t copy = std::min(MAX_PAYLOAD_SIZE, wireSize - offset);
        int ret = writeTsPacket(section + offset, copy, pid, payloadStart && (offset == 0));
        if (ret > 0) {
            offset += copy;
        } else {
            return ret;
        }
    }

    return static_cast<int>(offset);
}

int MpegTsWriter::writePesPacket(const uint8_t* nalData, size_t nalSize,
                                   int64_t pts, int64_t /*dts*/, bool keyframe) {
    // Build PES packet in a flat buffer, then split into TS packets.
    //
    // PES header (14 bytes fixed):
    //   0..2:   packet_start_code_prefix = 0x000001
    //   3:      stream_id = 0xE0 (H.264 video)
    //   4..5:   PES_packet_length (0 = unbounded for large NALs)
    //   6:      '10' (MPEG-2 version)
    //   7:      PTS_DTS_flags = 0x80 (PTS present, no DTS)
    //   8:      ESCR_flag=0, ES_rate_flag=0, DSM_trick_flag=0,
    //           additional_copy_info_flag=0, CRC_flags=0
    //   9:      PES_header_data_length = 0x05
    //   10..14: PTS (5 bytes), DTS would follow if PTS_DTS_flags = 0xC0
    // After header: optional stuffing bytes (0xFF), then NAL data

    // PTS in 90kHz units.  pts is in encoder frame-count units;
    // each frame occupies 90000/fps time base units.
    int64_t pts90k = (pts * 90LL) & 0x1FFFFFFFFLL;

    uint8_t pesHdr[14];
    pesHdr[0] = 0x00;
    pesHdr[1] = 0x00;
    pesHdr[2] = 0x01;
    pesHdr[3] = 0xE0;                                      // H.264 video stream
    pesHdr[4] = 0x00;                                      // PES_packet_length_hi (0 = unbounded)
    pesHdr[5] = 0x00;                                      // PES_packet_length_lo
    pesHdr[6] = 0x80;                                      // MPEG-2 PES, no scrambling, no priority, no alignment, no copyright, not original
    pesHdr[7] = 0x80;                                      // PTS only (0b11000000)
    pesHdr[8] = 0x05;                                      // PES_header_data_length = 5 bytes of PTS

    // PTS encoding (ISO-13818-1, section 2.4.3.7):
    //   '0010' || PTS[30..32] || '1' || PTS[15..30] || '1' || PTS[0..15] || '1'
    pesHdr[9] = (0x02 << 4) | ((pts90k >> 29) & 0x0E) | 0x01; // '0010' + 3 top bits of PTS + '1'
    pesHdr[10] = (pts90k >> 22) & 0xFF;                   // next 8 bits
    pesHdr[11] = ((pts90k >> 14) & 0xFE) | 0x01;          // marker + next 7 bits + '1'
    pesHdr[12] = (pts90k >> 7) & 0xFF;                   // next 8 bits
    pesHdr[13] = ((pts90k << 1) & 0xFE) | 0x01;          // marker + last 7 bits + '1'

    // Flat PES data: header(14) + NAL data
    size_t totalLen = 14 + nalSize;

    // --- PCR computation (27MHz) ---
    // PCR_base (33 bits) = pts90k * 300  (27MHz / 90kHz = 300)
    // PCR_ext  (9 bits)  = 0
    int64_t pcr27m = pts90k * 300LL;
    uint64_t pcrBase = (pcr27m / 300LL) & 0x1FFFFFFFFLL;  // 33-bit PCR_base
    uint8_t pcrExt = static_cast<uint8_t>(pcr27m % 300LL); // 9-bit PCR_ext

    // PCR encoding into 6 bytes (ISO 13818-1):
    //   byte[0] = (PCR_base >> 25) & 0xFF
    //   byte[1] = (PCR_base >> 17) & 0xFF
    //   byte[2] = (PCR_base >>  9) & 0xFF
    //   byte[3] = ((PCR_base & 0x1F8) >> 1) | ((PCR_ext >> 8) & 0x01)
    //   byte[4] = PCR_ext & 0xFF
    //   byte[5] = 0xFF (or reserved)
    uint8_t pcrBytes[6];
    pcrBytes[0] = (pcrBase >> 25) & 0xFF;
    pcrBytes[1] = (pcrBase >> 17) & 0xFF;
    pcrBytes[2] = (pcrBase >>  9) & 0xFF;
    pcrBytes[3] = static_cast<uint8_t>(((pcrBase & 0x1F8) >> 1) | ((static_cast<uint16_t>(pcrExt) >> 8) & 0x01));
    pcrBytes[4] = pcrExt & 0xFF;
    pcrBytes[5] = 0xFF;  // reserved

    // --- Decide whether this PES first packet needs PCR ---
    // Always inject PCR on keyframes; also every ~10 frames to keep PCR interval short.
    // Use a static counter to approximate time-based injection without a wall-clock timer.
    static int64_t pcrFrameCounter = 0;
    bool needPcr = keyframe || ((++pcrFrameCounter % 10) == 0);

    // --- Split across 188-byte TS packets ---
    size_t pesOffset = 0;
    size_t nalOffset = 0;
    size_t writeTotal = 0;

    while (pesOffset < 14 || nalOffset < nalSize) {
        bool first = (pesOffset == 0 && nalOffset == 0);

        // --- Adaptation field logic ---
        // Adaptation field structure (when needed):
        //   adaptation_field_length (1 byte)
        //   if length > 0:
        //     flags (1 byte): bit0=PCRF, bit1=OPCRF, bit2=SpliceCountdown, ...
        //     optional fields based on flags (PCR = 6 bytes when PCRF=1)
        //     stuffing bytes (0xFF) to fill remainder
        size_t hdrBytes = 4;     // TS header fixed at 4 bytes
        size_t afcLen = 0;       // adaptation field total bytes (including length byte itself)
        uint8_t afc = 0x10;      // payload only

        if (first) {
            // Determine what we need in the adaptation field
            size_t payloadNeeded = totalLen;
            size_t payloadAvail = MAX_PAYLOAD_SIZE;  // 184 bytes for payload

            // Adaptation field overhead: length byte + flags byte + optional fields
            size_t afcOverhead = 2;  // always 1 byte length + 1 byte flags

            size_t totalNeeded = 4 + afcOverhead + payloadNeeded;  // TS header + AFC + payload

            if (totalNeeded < TS_PACKET_SIZE) {
                // Need padding to reach 188 bytes
                size_t paddingBytes = TS_PACKET_SIZE - totalNeeded;
                size_t pcrBytesNeeded = needPcr ? 6 : 0;
                afcLen = afcOverhead + pcrBytesNeeded + paddingBytes;
                afc = 0x30;  // adaptation_field + payload
                hdrBytes += afcLen;
            } else if (needPcr) {
                // No padding needed, but still need space for PCR
                size_t pcrBytesNeeded = 6;
                afcLen = afcOverhead + pcrBytesNeeded;
                afc = 0x30;  // adaptation_field + payload
                hdrBytes += afcLen;
            }
            // else: payload fills the packet, no adaptation needed
        }

        uint8_t packet[TS_PACKET_SIZE];
        memset(packet, 0xFF, TS_PACKET_SIZE);

        // TS header
        packet[0] = 0x47;
        packet[1] = (first ? 0x40 : 0x00) | ((VIDEO_PID >> 8) & 0x1F);
        packet[2] = VIDEO_PID & 0xFF;
        packet[3] = afc | (continuityCounter_[VIDEO_PID] & 0x0F);
        continuityCounter_[VIDEO_PID] = (continuityCounter_[VIDEO_PID] + 1) & 0x0F;

        size_t payloadStart = hdrBytes;

        // Build adaptation field
        if (afcLen > 0) {
            packet[4] = static_cast<uint8_t>(afcLen - 1);  // afcLen includes the length byte itself
            size_t afcDataPos = 5;

            // flags byte
            uint8_t flags = needPcr ? 0x10 : 0x00;  // bit4 = PCR_flag
            packet[afcDataPos++] = flags;

            // PCR
            if (needPcr) {
                memcpy(packet + afcDataPos, pcrBytes, 6);
                afcDataPos += 6;
            }

            // Stuffing: fill remaining adaptation bytes with 0xFF
            if (afcDataPos < 4 + afcLen) {
                memset(packet + afcDataPos, 0xFF, 4 + afcLen - afcDataPos);
            }

            payloadStart = 4 + afcLen;
        }

        size_t payloadSpace = TS_PACKET_SIZE - payloadStart;
        size_t written = 0;

        // Copy PES header
        if (pesOffset < 14) {
            size_t hdrLeft = 14 - pesOffset;
            size_t hdrCopy = std::min(hdrLeft, payloadSpace);
            memcpy(packet + payloadStart + written, pesHdr + pesOffset, hdrCopy);
            pesOffset += hdrCopy;
            written += hdrCopy;
        }

        // Copy NAL data
        if (nalOffset < nalSize && written < payloadSpace) {
            size_t nalLeft = nalSize - nalOffset;
            size_t nalCopy = std::min(nalLeft, payloadSpace - written);
            memcpy(packet + payloadStart + written, nalData + nalOffset, nalCopy);
            nalOffset += nalCopy;
            written += nalCopy;
        }

        int ret = mediaWrite(packet, TS_PACKET_SIZE);
        if (ret > 0) {
            writeTotal += ret;
        }
        else {
            return ret;
        }
    }

    return static_cast<int>(writeTotal);
}

int MpegTsWriter::writeTsPacket(const uint8_t* data, size_t size, uint16_t pid, bool payloadStart) {
    uint8_t packet[TS_PACKET_SIZE];
    memset(packet, 0xFF, TS_PACKET_SIZE);

    packet[0] = 0x47;
    packet[1] = (payloadStart ? 0x40 : 0x00) | ((pid >> 8) & 0x1F);
    packet[2] = pid & 0xFF;
    packet[3] = 0x10 | (continuityCounter_[pid] & 0x0F);
    continuityCounter_[pid] = (continuityCounter_[pid] + 1) & 0x0F;

    size_t copy = std::min(size, MAX_PAYLOAD_SIZE);
    memcpy(packet + 4, data, copy);

    return mediaWrite(packet, TS_PACKET_SIZE);
}

void MpegTsWriter::crc32(const uint8_t* data, size_t len, uint8_t out[4]) {
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i] << 24;
        for (int j = 0; j < 8; j++) {
            if (crc & 0x80000000) {
                crc = (crc << 1) ^ 0x04C11DB7;
            } else {
                crc <<= 1;
            }
        }
    }
    out[0] = (crc >> 24) & 0xFF;
    out[1] = (crc >> 16) & 0xFF;
    out[2] = (crc >> 8) & 0xFF;
    out[3] = crc & 0xFF;
}

int MpegTsWriter::mediaWrite(const uint8_t* data, size_t len) {
    return (int)storage_->write(data, len);
}
