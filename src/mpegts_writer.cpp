#include "mpegts_writer.h"
#include <iostream>
#include <cstring>
#include <algorithm>

const size_t MpegTsWriter::TS_PACKET_SIZE;
const size_t MpegTsWriter::MAX_PAYLOAD_SIZE;
const uint16_t MpegTsWriter::PAT_PID;
const uint16_t MpegTsWriter::PMT_PID;
const uint16_t MpegTsWriter::VIDEO_PID;

MpegTsWriter::MpegTsWriter()
    : width_(0), height_(0), fps_(0),
      recording_(false), initialized_(false), videoPtsOffset_(0) {
    memset(continuityCounter_, 0, sizeof(continuityCounter_));
}

MpegTsWriter::~MpegTsWriter() {
    close();
}

bool MpegTsWriter::init(const std::string& filename, int width, int height, int fps,
                        const std::vector<uint8_t>& /*sps*/, const std::vector<uint8_t>& /*pps*/) {
    if (initialized_) {
        std::cerr << "MpegTsWriter: Already initialized" << std::endl;
        return false;
    }

    if (!mediaOpen(filename)) {
        std::cerr << "MpegTsWriter: Failed to open file: " << filename << std::endl;
        return false;
    }

    width_ = width;
    height_ = height;
    fps_ = fps;

    writePat();
    writePmt();

    recording_ = true;
    initialized_ = true;

    std::cout << "MpegTsWriter: Created MPEG-TS file: " << filename
              << " (" << width << "x" << height << "@" << fps << ")" << std::endl;

    return true;
}

void MpegTsWriter::close() {
    if (!initialized_) {
        return;
    }

    recording_ = false;

    mediaClose();

    initialized_ = false;
    std::cout << "MpegTsWriter: Closed" << std::endl;
}

void MpegTsWriter::writeFrame(const H264Encoder::EncodedFrame& frame) {
    if (!initialized_ || !recording_ || !mediaIsOpen()) {
        return;
    }

    if (frame.data == nullptr || frame.size == 0) {
        return;
    }

    uint8_t* data = frame.data;
    size_t size = frame.size;
    size_t offset = 0;

    // Check for 4-byte big-endian length prefix (used by some encoders)
    if (size >= 4) {
        uint32_t lenField = (static_cast<uint32_t>(data[0]) << 24) |
                            (static_cast<uint32_t>(data[1]) << 16) |
                            (static_cast<uint32_t>(data[2]) << 8) |
                            static_cast<uint32_t>(data[3]);
        if (size - 4 == static_cast<size_t>(lenField)) {
            offset = 4;  // skip length prefix, MPEG-TS does not use it
        }
    }

    // Skip start code 0x00 0x00 0x00 0x01 or 0x00 0x00 0x01
    if (size >= 4 + offset && data[offset] == 0x00 && data[offset + 1] == 0x00 &&
        data[offset + 2] == 0x00 && data[offset + 3] == 0x01) {
        offset += 4;
    } else if (size >= 3 + offset && data[offset] == 0x00 && data[offset + 1] == 0x00 &&
               data[offset + 2] == 0x01) {
        offset += 3;
    }

    data[0] = 0;
    data[1] = 0;
    data[2] = 0;
    data[3] = 1;
    offset = 0;

    size_t nalSize = size - offset;
    if (nalSize == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    writePesPacket(data + offset, nalSize, frame.pts, frame.dts, frame.keyframe);
}

void MpegTsWriter::setRecording(bool recording) {
    recording_ = recording;
}

void MpegTsWriter::writePat() {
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

    writeSection(section, 12, PAT_PID, true);
}

void MpegTsWriter::writePmt() {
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

    writeSection(section, 17, PMT_PID, true);
}

void MpegTsWriter::writeSection(const uint8_t* data, size_t size, uint16_t pid, bool payloadStart) {
    // Build the complete PSI section on the wire:
    //   pointer_field(1) + section (size bytes) + CRC_32(4)
    // pointer_field = 0x00 (first section starts immediately)

    // section_length field in data[1..2] (after table_id) gives bytes from
    // section_length field to CRC inclusive
    size_t sectionLengthField = ((data[1] << 8) | data[2]) & 0xFFF;
    // Total wire bytes: pointer_field(1) + section_syntax(1) + section_length(2) + body(section_length-3) + CRC(4)
    size_t totalSectionBytes = 1 + sectionLengthField + 4;  // includes the CRC already

    uint8_t section[512];
    if (totalSectionBytes + 1 > sizeof(section)) return;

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
        writeTsPacket(section + offset, copy, pid, payloadStart && (offset == 0));
        offset += copy;
    }
}

void MpegTsWriter::writePesPacket(const uint8_t* nalData, size_t nalSize,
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
    int64_t pts90k = (pts * 90000LL / fps_) & 0x1FFFFFFFFLL;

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

    // Split across 188-byte TS packets
    size_t pesOffset = 0;   // 
    size_t nalOffset = 0;   // 
    while (pesOffset < 14 || nalOffset < nalSize) {
        bool first = (pesOffset == 0 && nalOffset == 0);

        // Compute adaptation field to fill packet to exactly 188 bytes
        // AFC padding is only used on the first packet when payload doesn't fill it
        size_t hdrBytes = 4;  // TS header
        size_t afcLen = 0;    // adaptation field length (0 = no adaptation)
        uint8_t afc = 0x10;   // payload only (default for continuation/filled packets)

        if (first) {
            size_t payloadNeeded = totalLen;
            if (payloadNeeded < MAX_PAYLOAD_SIZE) {
                // Need adaptation bytes to pad up to 188 bytes
                afcLen = static_cast<uint8_t>(MAX_PAYLOAD_SIZE - payloadNeeded);
                afc = 0x30;  // adaptation_field + payload
                hdrBytes += 1 + afcLen;  // +1 for adaptation_field_length byte itself
            }
        }

        uint8_t packet[TS_PACKET_SIZE];
        memset(packet, 0xFF, TS_PACKET_SIZE);  // fill unused with 0xFF

        // TS header
        packet[0] = 0x47;
        packet[1] = (first ? 0x40 : 0x00) | ((VIDEO_PID >> 8) & 0x1F);
        packet[2] = VIDEO_PID & 0xFF;
        packet[3] = afc | (continuityCounter_[VIDEO_PID] & 0x0F);
        continuityCounter_[VIDEO_PID] = (continuityCounter_[VIDEO_PID] + 1) & 0x0F;

        size_t payloadStart = hdrBytes;

        // Adaptation field (padding on first packet only)
        if (afcLen > 0) {
            packet[4] = static_cast<uint8_t>(afcLen);
            memset(packet + 5, 0xFF, afcLen);
            payloadStart = 4 + 1 + afcLen;
        }

        size_t payloadSpace = TS_PACKET_SIZE - payloadStart;
        size_t written = 0;
    
        // 
        if (pesOffset < 14) {
            size_t hdrLeft = 14 - pesOffset;
            size_t hdrCopy = std::min(hdrLeft, payloadSpace);
            memcpy(packet + payloadStart + written, pesHdr + pesOffset, hdrCopy);
            pesOffset += hdrCopy;
            written += hdrCopy;
        }
    
        // 
        if (nalOffset < nalSize && written < payloadSpace) {
            size_t nalLeft = nalSize - nalOffset;
            size_t nalCopy = std::min(nalLeft, payloadSpace - written);
            memcpy(packet + payloadStart + written, nalData + nalOffset, nalCopy);
            nalOffset += nalCopy;
            written += nalCopy;
        }

        mediaWrite(packet, TS_PACKET_SIZE);
    }
}

void MpegTsWriter::writeTsPacket(const uint8_t* data, size_t size, uint16_t pid, bool payloadStart) {
    uint8_t packet[TS_PACKET_SIZE];
    memset(packet, 0xFF, TS_PACKET_SIZE);

    packet[0] = 0x47;
    packet[1] = (payloadStart ? 0x40 : 0x00) | ((pid >> 8) & 0x1F);
    packet[2] = pid & 0xFF;
    packet[3] = 0x10 | (continuityCounter_[pid] & 0x0F);
    continuityCounter_[pid] = (continuityCounter_[pid] + 1) & 0x0F;

    size_t copy = std::min(size, MAX_PAYLOAD_SIZE);
    memcpy(packet + 4, data, copy);

    mediaWrite(packet, TS_PACKET_SIZE);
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

bool MpegTsWriter::mediaOpen(const std::string& filename) {
    file_.open(filename, std::ios::binary | std::ios::trunc);
    return file_.is_open();
}

void MpegTsWriter::mediaClose() {
    if (file_.is_open()) {
        file_.flush();
        file_.close();
    }
}

bool MpegTsWriter::mediaIsOpen() {
    return file_.is_open();
}

void MpegTsWriter::mediaWrite(uint8_t* data, size_t len) {
    file_.write(reinterpret_cast<const char*>(data), len);
}
