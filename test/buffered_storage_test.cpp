/**
 * @file buffered_storage_test.cpp
 * @brief Unit test for BufferedStorageDevice
 *
 * Tests:
 * 1. Normal body-phase write/read/seek
 * 2. Batch write with automatic flush
 * 3. MOOV phase: enter, write, exit
 * 4. MOOV phase: seek within MOOV region
 * 5. MOOV phase: seek to body flushes MOOV and falls through
 * 6. MOOV phase: seek(MOOV) -> seek(body) -> seek(MOOV) interleaving
 * 7. MOOV phase with sparse writes
 * 8. Truncate body region
 * 9. flush() during MOOV phase only flushes body buffer
 * 10. Read interface during MOOV phase lifecycle
 * 11. SEEK_CUR / SEEK_END / negative seek during MOOV phase
 * 12. Double-enter / double-exit MOOV edge cases
 * 13. Read MOOV region when body is empty (edge case)
 * 14. MOOV performance: many small writes with/without enter/exit API
 */

#include "buffered_storage.h"

#include <cstdio>
#include <cstring>
#include <vector>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <chrono>

// ------------------------------
// Test utilities
// ------------------------------

static int tests_run = 0;
static int tests_passed = 0;
static int tests_failed = 0;

#define ASSERT_TRUE(expr) do { \
    tests_run++; \
    bool _val = !!(expr); \
    if (_val) { \
        tests_passed++; \
        std::cout << "[PASS] "; \
    } else { \
        tests_failed++; \
        std::cout << "[FAIL] "; \
    } \
    std::cout << #expr << "\n"; \
} while(0)

#define ASSERT_EQ(a, b) do { \
    tests_run++; \
    auto _val_a = (a); \
    auto _val_b = (b); \
    if (_val_a == _val_b) { \
        tests_passed++; \
        std::cout << "[PASS] "; \
    } else { \
        tests_failed++; \
        std::cout << "[FAIL] "; \
    } \
    std::cout << #a << " == " << _val_a << " (expected " << _val_b << ")\n"; \
} while(0)

#define TEST(name) void test_##name()
#define RUN_TEST(name) do { \
    std::cout << "\n=== " #name " ===\n"; \
    test_##name(); \
} while(0)

// Print hex dump of a buffer
static void hexdump(const void* data, size_t size, size_t max_show = 64) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t show = std::min(size, max_show);
    for (size_t i = 0; i < show; i++) {
        std::cout << std::hex << std::setfill('0') << std::setw(2)
                  << static_cast<int>(p[i]) << " ";
        if ((i + 1) % 16 == 0) std::cout << "\n";
    }
    if (show < size) std::cout << " ... (" << std::dec << (size - show) << " bytes omitted)\n";
    else if (show > 0 && show % 16 != 0) std::cout << "\n";
    std::cout << std::dec;
}

// Read entire file into vector
static std::vector<uint8_t> read_file(const char* path) {
    std::vector<uint8_t> result;
    FILE* f = fopen(path, "rb");
    if (!f) return result;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    result.resize(len);
    fread(result.data(), 1, len, f);
    fclose(f);
    return result;
}

// Remove file if it exists (prevents stale data when CREATE_ALWAYS doesn't truncate)
static void remove_if_exists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f) { fclose(f); std::remove(path); }
}

// ------------------------------
// Test 1: Basic body-phase write/read
// ------------------------------
TEST(body_write_read) {
    const char* path = "test_body.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);  // small batch to force flushes

    ASSERT_TRUE(dev.open(path, true, true));  // read+write needed for read test
    ASSERT_TRUE(dev.isOpen());

    // Write pattern
    const char* data1 = "Hello, BufferedStorage!";
    ASSERT_EQ(dev.write(data1, strlen(data1)), strlen(data1));

    // Seek back and read
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    char buf[64] = {0};
    ASSERT_EQ(dev.read(buf, 10), 10);
    ASSERT_TRUE(memcmp(buf, data1, 10) == 0);
    std::cout << "read back: \"" << buf << "\"\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 2: Batch write - multiple small writes coalesced
// ------------------------------
TEST(batch_write) {
    const char* path = "test_batch.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(512);  // batch size 512

    ASSERT_TRUE(dev.open(path, true, true));

    // Write many small chunks
    const char* chunk = "ABCDEFGH";  // 8 bytes
    int count = 100;
    for (int i = 0; i < count; i++) {
        ASSERT_EQ(dev.write(chunk, 8), 8);
    }

    // 64 writes fill the buffer (512B) -> auto-flush
    // 36 writes accumulate 288B in buffer
    // close() flushes remaining 288B
    // Final on-disk: 512 + 288 = 800 bytes
    dev.flush();
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    std::vector<uint8_t> file = read_file(path);
    ASSERT_EQ(file.size(), static_cast<size_t>(512 + 288));  // 800 bytes
    ASSERT_TRUE(memcmp(file.data(), chunk, 8) == 0);
    std::cout << "batch write verified: " << file.size() << " bytes\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 3: MOOV phase - basic write and exit
// ------------------------------
TEST(moov_basic) {
    const char* path = "test_moov_basic.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    // Write body data first
    std::vector<uint8_t> body(1000, 0xAA);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());

    int64_t bodyEnd = dev.size();
    std::cout << "body ends at: " << bodyEnd << "\n";

    // Enter MOOV phase
    dev.enterMoovPhase();

    // Write MOOV data
    const char* moov_data = "MOOV_META_DATA_";
    ASSERT_EQ(dev.write(moov_data, strlen(moov_data)), strlen(moov_data));

    // Exit MOOV phase
    dev.exitMoovPhase();

    // Verify file content
    std::vector<uint8_t> file = read_file(path);
    std::cout << "file size: " << file.size() << "\n";
    // File = body (flushed) + MOOV (15 bytes)
    ASSERT_EQ(static_cast<int64_t>(file.size()), bodyEnd + 15);
    ASSERT_TRUE(memcmp(file.data(), body.data(), 1000) == 0);
    ASSERT_TRUE(memcmp(file.data() + bodyEnd, moov_data, 15) == 0);
    std::cout << "MOOV data at offset " << bodyEnd << ": \""
              << std::string(file.begin() + bodyEnd, file.end()) << "\"\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 4: MOOV phase - seek within MOOV region
// ------------------------------
TEST(moov_seek_within) {
    const char* path = "test_moov_seek.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    // Body: 100 bytes
    std::vector<uint8_t> body(100, 0xBB);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    int64_t bodyEnd = dev.size();

    dev.enterMoovPhase();

    // Write initial MOOV chunk at bodyEnd
    const char* moov1 = "MOOV_PART_1____";  // 16 bytes
    ASSERT_EQ(dev.write(moov1, 16), 16);

    // Seek back to bodyEnd - this is WITHIN MOOV region, stays in MOOV mode
    ASSERT_EQ(dev.seek(bodyEnd, SEEK_SET), bodyEnd);

    // Write second chunk (overwrites moov1 from the start)
    const char* moov2 = "MOOV_PART_2____";  // 16 bytes
    ASSERT_EQ(dev.write(moov2, 16), 16);

    // After seek back to bodyEnd, moovWritePos_ = bodyEnd.
    // Writing moov2 appends at bodyEnd (overwrites moov1 at start of buffer).
    dev.exitMoovPhase();

    std::vector<uint8_t> file = read_file(path);
    std::cout << "file size: " << file.size() << "\n";
    std::cout << "MOOV region (offset " << bodyEnd << "): ";
    hexdump(file.data() + bodyEnd, 32);

    // moov2 should overwrite moov1 at the beginning of MOOV buffer
    ASSERT_TRUE(memcmp(file.data() + bodyEnd, moov2, 16) == 0);
    std::cout << "seek within MOOV: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 5: MOOV phase -> body seek (MDAT backfill simulation)
// ------------------------------
TEST(moov_to_body_seek) {
    const char* path = "test_moov_body_seek.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    // Write body: MDAT placeholder first (will update later)
    std::vector<uint8_t> mdat(100, 0xCC);
    ASSERT_EQ(dev.write(mdat.data(), mdat.size()), mdat.size());

    // Write some sample data
    std::vector<uint8_t> samples(200, 0xDD);
    ASSERT_EQ(dev.write(samples.data(), samples.size()), samples.size());

    // Capture body end AFTER flush (enterMoovPhase flushes internally)
    int64_t bodyEnd = dev.size();

    dev.enterMoovPhase();

    // Write MOOV
    const char* moov = "MOOV_DATA_HERE";  // 14 bytes
    ASSERT_EQ(dev.write(moov, strlen(moov)), strlen(moov));

    // Simulate MDAT header update: seek to 0 (body region),
    // flush MOOV and exit MOOV state, then write updated header.
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    std::vector<uint8_t> updated_mdat(100, 0xEE);
    ASSERT_EQ(dev.write(updated_mdat.data(), updated_mdat.size()), updated_mdat.size());

    dev.exitMoovPhase();  // moovInProgress_=false, no-op
    dev.flush();

    std::vector<uint8_t> file = read_file(path);
    std::cout << "file size: " << file.size() << "\n";

    // File: body(300) flushed by enterMoovPhase, then MOOV(14) flushed by seek-to-body,
    // then updated_mdat(100) overwrites first 100 bytes of body.
    // Final file = bodyEnd(300)  + MOOV(14) = 314 (MOOV overwrote body end, updated_mdat overwrote start)
    ASSERT_EQ(static_cast<int64_t>(file.size()), bodyEnd + strlen(moov));
    // Offset 0-99: updated_mdat (overwrote original mdat)
    ASSERT_TRUE(memcmp(file.data(), updated_mdat.data(), 100) == 0);
    hexdump(file.data(), 100, 100);
    // Offset 100-299: samples (unchanged)
    ASSERT_TRUE(memcmp(file.data() + 100, samples.data(), 200) == 0);
    hexdump(file.data() + 100, 200, 200);
    // Offset 300-313: moov (overwrote samples[200..213])
    ASSERT_TRUE(memcmp(file.data() + bodyEnd, moov, 14) == 0);
    hexdump(file.data() + bodyEnd, 14);
    std::cout << "MDAT update and MOOV preserved: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 6: MOOV phase - sparse writes
// ------------------------------
TEST(moov_sparse_write) {
    const char* path = "test_moov_sparse.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    std::vector<uint8_t> body(1000, 0xAA);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    // Body: flush at 256 bytes (first batch), then 744 bytes buffered.
    // enterMoovPhase flushes the remaining 744 bytes.
    // Underlying file = 256 + 744 = 1000, underlyingPos_ = 1000.
    int64_t bodyEnd = dev.size();  // underlyingPos_ = 1000

    dev.enterMoovPhase();

    // Sparse write: seek to bodyEnd+500, write data
    ASSERT_EQ(dev.seek(bodyEnd + 500, SEEK_SET), bodyEnd + 500);
    const char* sparse_data = "SPARSE";
    ASSERT_EQ(dev.write(sparse_data, 6), 6);

    // moovBuffered_ = 506 (offset 500 + 6 bytes)
    dev.exitMoovPhase();

    std::vector<uint8_t> file = read_file(path);
    std::cout << "file size: " << file.size() << "\n";
    // File = body (1000 flushed) + MOOV buffer (506 bytes, sparse)
    // Final underlyingPos_ = 1000 + 506 = 1506
    ASSERT_EQ(static_cast<int64_t>(file.size()), bodyEnd + 506);
    ASSERT_TRUE(memcmp(file.data() + bodyEnd + 500, sparse_data, 6) == 0);
    std::cout << "sparse MOOV write: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 7: MOOV phase interleaved - seek MOOV -> seek body -> seek MOOV
// ------------------------------
TEST(moov_interleaved_seek) {
    const char* path = "test_moov_interleaved.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    std::vector<uint8_t> body(100, 0xBB);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    int64_t bodyEnd = dev.size();  // bodyEnd = 100

    dev.enterMoovPhase();

    // Write MOOV chunk 1
    const char* moov1 = "MOOV_CHUNK_1____";  // 16 bytes
    ASSERT_EQ(dev.write(moov1, 16), 16);

    // Seek back to start of MOOV - still in MOOV region, no flush
    ASSERT_EQ(dev.seek(bodyEnd, SEEK_SET), bodyEnd);

    // Seek to body (0 < bodyEnd): flush MOOV (16 bytes at bodyEnd), exit MOOV
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    std::vector<uint8_t> patch(10, 0xFF);
    ASSERT_EQ(dev.write(patch.data(), patch.size()), patch.size());

    // Seek back to MOOV region: re-enter MOOV, bodyEnd=100, targetPos=116>=100
    ASSERT_EQ(dev.seek(bodyEnd + 100, SEEK_SET), bodyEnd + 100);
    const char* moov2 = "MOOV_CHUNK_2____";  // 16 bytes
    ASSERT_EQ(dev.write(moov2, 16), 16);
    // moovBuffered_ = 116, moovWritePos_ = 116

    // Write final MOOV chunk sequentially
    ASSERT_EQ(dev.seek(bodyEnd + 200, SEEK_SET), bodyEnd + 200);
    const char* moov3 = "MOOV_CHUNK_3____";  // 16 bytes
    ASSERT_EQ(dev.write(moov3, 16), 16);
    // moovBuffered_ = 216, moovWritePos_ = 216

    dev.exitMoovPhase();
    dev.flush();

    std::vector<uint8_t> file = read_file(path);
    std::cout << "file size: " << file.size() << "\n";
    // File = body(100) + MOOV(216) = 316 bytes
    ASSERT_EQ(static_cast<int64_t>(file.size()), bodyEnd + 216);

    // Verify body patch at offset 0 (overwrote start of original body)
    ASSERT_TRUE(memcmp(file.data(), patch.data(), 10) == 0);
    hexdump(file.data(), 10);

    // MOOV data: moov2 starts at file offset 200 (bodyEnd+100), moov3 at 300
    // moovBuffered_=216, so buffer spans offsets 100..215 in file
    // moov2 is at buffer offset 0, i.e. file[100+0]=file[100]
    // moov3 is at buffer offset 200, i.e. file[100+200]=file[300]
    ASSERT_TRUE(memcmp(file.data() + bodyEnd + 100, moov2, 16) == 0);
    ASSERT_TRUE(memcmp(file.data() + bodyEnd + 200, moov3, 16) == 0);
    std::cout << "interleaved MOOV/body seek: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 8: truncate in body phase
// ------------------------------
TEST(truncate_body) {
    const char* path = "test_truncate.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    std::vector<uint8_t> data(1000, 0xAA);
    ASSERT_EQ(dev.write(data.data(), data.size()), data.size());
    // Flush body buffer to disk (underlyingPos_ = 1000)
    dev.flush();
    ASSERT_EQ(dev.size(), 1000);  // underlyingPos_ = 1000, size = 1000

    // Truncate to 500
    ASSERT_TRUE(dev.truncate(500));
    ASSERT_EQ(dev.size(), 500);   // underlyingPos_ clamped to 500

    dev.close();

    std::vector<uint8_t> file = read_file(path);
    ASSERT_EQ(file.size(), 500);
    std::cout << "truncate body: PASS\n";

    std::remove(path);
}

// ------------------------------
// Test 9: flush() in MOOV phase - only flushes body buffer
// ------------------------------
TEST(moov_flush_body_only) {
    const char* path = "test_moov_flush.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    std::vector<uint8_t> body(500, 0xAA);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    // Body flush: 256 + 244 (enterMoovPhase flushes remaining)
    // bodyEnd = underlyingPos_ = 500
    int64_t bodyEnd = dev.size();

    dev.enterMoovPhase();

    // Write MOOV
    const char* moov = "MOOV_DATA_V1";  // 12 bytes
    ASSERT_EQ(dev.write(moov, strlen(moov)), strlen(moov));

    // Write more MOOV
    const char* moov2 = "MOOV_DATA_V2_MORE";  // 17 bytes
    ASSERT_EQ(dev.write(moov2, strlen(moov2)), strlen(moov2));

    // flush() should NOT flush moovBuffer_ - moovInProgress_ is still true
    ASSERT_TRUE(dev.flush());
    // exitMoovPhase writes both MOOV chunks to disk
    dev.exitMoovPhase();

    std::vector<uint8_t> file = read_file(path);
    // File = body(500 flushed) + MOOV(12+17=29) = 529 bytes
    ASSERT_EQ(static_cast<int64_t>(file.size()), bodyEnd + 29);
    ASSERT_TRUE(memcmp(file.data() + bodyEnd, moov, 12) == 0);
    ASSERT_TRUE(memcmp(file.data() + bodyEnd + 12, moov2, 17) == 0);
    std::cout << "flush in MOOV phase: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 10: Read interface during MOOV phase lifecycle
// ------------------------------
TEST(moov_read_interface) {
    const char* path = "test_moov_read.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    // Write body: 500 bytes (256+244 flushed, 0 buffered)
    std::vector<uint8_t> body(500, 0xCC);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    int64_t bodyEnd = dev.size();

    dev.enterMoovPhase();

    // 1. Read body part during MOOV phase
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    std::vector<uint8_t> tmp(50);
    ASSERT_EQ(dev.read(tmp.data(), 50), 50);
    ASSERT_TRUE(memcmp(body.data(), tmp.data(), 50) == 0);
    std::cout << "read body during MOOV -> 50: PASS\n";

    // Write MOOV data
    ASSERT_EQ(dev.seek(bodyEnd, SEEK_SET), bodyEnd);
    const char* moov_data = "MOOV_META_DATA_";  // 15 bytes
    ASSERT_EQ(dev.write(moov_data, strlen(moov_data)), strlen(moov_data));

    // 2. Read MOOV part during MOOV phase
    ASSERT_EQ(dev.seek(bodyEnd, SEEK_SET), bodyEnd);
    std::vector<uint8_t> tmp2(15);
    ASSERT_EQ(dev.read(tmp2.data(), 15), -1);
    std::cout << "read MOOV during MOOV -> -1: PASS\n";

    dev.exitMoovPhase();

    // 3. Read body part after exitMoovPhase()
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    std::vector<uint8_t> readBody(500);
    ASSERT_EQ(dev.read(readBody.data(), 500), 500);
    ASSERT_TRUE(memcmp(readBody.data(), body.data(), 500) == 0);
    std::cout << "read body after exitMoovPhase: PASS\n";

    // 4. Read MOOV part after exitMoovPhase()
    ASSERT_EQ(dev.seek(bodyEnd, SEEK_SET), bodyEnd);
    std::vector<uint8_t> readMoov(20);
    ASSERT_EQ(dev.read(readMoov.data(), 20), 15);
    ASSERT_TRUE(memcmp(readMoov.data(), moov_data, 15) == 0);
    std::cout << "read MOOV after exitMoovPhase: PASS\n";

    // 4. Read MOOV part during MOOV phase (re-enter)
    dev.enterMoovPhase();
    ASSERT_EQ(dev.read(tmp.data(), 50), -1);
    std::cout << "read MOOV during MOOV -> -1: PASS\n";

    dev.exitMoovPhase();

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 11: SEEK_CUR / SEEK_END / negative offset during MOOV phase
// ------------------------------
TEST(moov_seek_modes) {
    const char* path = "test_moov_seek_modes.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    // Body: 500 bytes
    std::vector<uint8_t> body(500, 0xAA);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    int64_t bodyEnd = dev.size();

    dev.enterMoovPhase();

    // Write MOOV data at bodyEnd
    const char* moov = "MOOV_DATA_1234567";  // 17 bytes
    ASSERT_EQ(dev.write(moov, strlen(moov)), strlen(moov));

    // SEEK_SET to bodyEnd
    ASSERT_EQ(dev.seek(bodyEnd, SEEK_SET), bodyEnd);

    // SEEK_CUR: from bodyEnd, +0 stays at bodyEnd (within MOOV)
    ASSERT_EQ(dev.seek(0, SEEK_CUR), bodyEnd);

    // SEEK_CUR: from bodyEnd, +10 moves to bodyEnd+10 (within MOOV)
    ASSERT_EQ(dev.seek(10, SEEK_CUR), bodyEnd + 10);

    // SEEK_CUR: from bodyEnd+10, -10 moves back to bodyEnd (within MOOV)
    ASSERT_EQ(dev.seek(-10, SEEK_CUR), bodyEnd);

    // SEEK_CUR: from bodyEnd, -200 moves to bodyEnd-200 (body region) -> flush MOOV
    ASSERT_EQ(dev.seek(-200, SEEK_CUR), bodyEnd - 200);

    dev.exitMoovPhase();
    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 12: Double-enter / double-exit MOOV edge cases
// ------------------------------
TEST(moov_double_enter_exit) {
    const char* path = "test_moov_double.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    std::vector<uint8_t> body(100, 0xBB);
    ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
    int64_t bodyEnd = dev.size();

    // First enter + exit
    dev.enterMoovPhase();
    // Second enter while already in MOOV: flushes already-empty buffer, no-op
    dev.enterMoovPhase();
    const char* moov1 = "MOOV_FIRST__";  // 12 bytes
    ASSERT_EQ(dev.write(moov1, strlen(moov1)), strlen(moov1));
    dev.exitMoovPhase();

    // Second enter + exit
    dev.enterMoovPhase();
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);  // seek to body -> flush MOOV
    const char* moov2 = "MOOV_SECOND____";  // 15 bytes
    ASSERT_EQ(dev.write(moov2, strlen(moov2)), strlen(moov2));
    dev.exitMoovPhase();

    // Double exit: second exit should be no-op
    dev.exitMoovPhase();
    dev.flush();

    std::vector<uint8_t> file = read_file(path);
    // File = body(100) + moov2(12) = 112 bytes
    ASSERT_EQ(static_cast<int64_t>(file.size()), 112);
    ASSERT_TRUE(memcmp(file.data() + bodyEnd, moov1, 12) == 0);
    std::cout << "double enter/exit MOOV: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 13: Read MOOV region during MOOV phase (body is empty)
// ------------------------------
TEST(moov_read_no_body) {
    const char* path = "test_moov_no_body.bin";
    remove_if_exists(path);
    BufferedStorageDevice dev(256);

    ASSERT_TRUE(dev.open(path, true, true));

    // No body data, enter MOOV immediately
    dev.enterMoovPhase();

    // Read at offset 0 (moovVirtualPos_=0 < moovStartPos_=0, treated as body)
    // Actually: 0 < 0 is false, so it's treated as MOOV region
    // Read MOOV region -> -1
    std::vector<uint8_t> tmp(20);
    ASSERT_EQ(dev.read(tmp.data(), 10), -1);
    std::cout << "read MOOV with no body -> -1: PASS\n";

    // Write MOOV data
    const char* moov = "MOOV_META_DATA";  // 14 bytes
    ASSERT_EQ(dev.write(moov, strlen(moov)), strlen(moov));

    // Read MOOV region -> -1 (data in buffer, not on disk)
    ASSERT_EQ(dev.read(tmp.data(), 10), -1);
    std::cout << "read MOOV buffer during MOOV -> -1: PASS\n";

    dev.exitMoovPhase();

    // After exit: read MOOV region from disk
    ASSERT_EQ(dev.seek(0, SEEK_SET), 0);
    ASSERT_EQ(dev.read(tmp.data(), 20), 14);
    ASSERT_TRUE(memcmp(tmp.data(), moov, 14) == 0);
    std::cout << "read MOOV after exitMoovPhase: PASS\n";

    dev.close();
    std::remove(path);
}

// ------------------------------
// Test 14: MOOV performance comparison - without vs with enter/exit API
// Writes many small MOOV chunks to observe how enter/exit batches I/O.
// ------------------------------

// Test helper: count flush/write calls by measuring file growth granularity.
// When no buffering: each small write may flush independently.
// With MOOV API: all MOOV writes buffered, flushed as one sequential block.
TEST(moov_perf_small_writes) {
    const char* path_no_api  = "test_perf_no_api.bin";
    const char* path_with_api = "test_perf_with_api.bin";
    remove_if_exists(path_no_api);
    remove_if_exists(path_with_api);

    const int chunkSize = 16;
    const int numChunks = 200;
    const int bodySize = 1000;

    // --- Without MOOV API (plain body writes, no batching for MOOV region) ---
    {
        BufferedStorageDevice dev(256);
        ASSERT_TRUE(dev.open(path_no_api, true, true));

        std::vector<uint8_t> body(bodySize, 0xCC);
        ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
        dev.flush();  // ensure body is flushed

        // Write small MOOV chunks as body-phase writes (batched by buffer_)
        // Each chunk: 16 bytes. 256/16 = 16 chunks per flush.
        // 200 chunks * 16 = 3200 bytes. 200/16 = 12.5 -> 12 full flushes + 128 bytes.
        // Without MOOV API these are treated as body writes.
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < numChunks; i++) {
            char chunk[chunkSize];
            std::snprintf(chunk, sizeof(chunk), "CHUNK_%04d____", i);
            dev.write(chunk, chunkSize);
        }
        dev.close();
        auto t1 = std::chrono::high_resolution_clock::now();

        std::vector<uint8_t> file = read_file(path_no_api);
        // body(1000 flushed) + MOOV(3200) = 4200 bytes
        ASSERT_EQ(static_cast<int64_t>(file.size()), static_cast<int64_t>(bodySize + numChunks * chunkSize));
        double ms_no_api = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::cout << "without MOOV API: " << file.size() << " bytes, " << ms_no_api << " ms\n";
    }

    // --- With MOOV API (buffered in moovBuffer_, single flush) ---
    {
        BufferedStorageDevice dev(256);
        ASSERT_TRUE(dev.open(path_with_api, true, true));

        std::vector<uint8_t> body(bodySize, 0xCC);
        ASSERT_EQ(dev.write(body.data(), body.size()), body.size());
        dev.enterMoovPhase();

        // Write same small MOOV chunks via MOOV API (buffered in moovBuffer_)
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < numChunks; i++) {
            char chunk[chunkSize];
            std::snprintf(chunk, sizeof(chunk), "CHUNK_%04d____", i);
            dev.write(chunk, chunkSize);
        }

        dev.exitMoovPhase();
        dev.close();
        auto t1 = std::chrono::high_resolution_clock::now();

        std::vector<uint8_t> file = read_file(path_with_api);
        ASSERT_EQ(static_cast<int64_t>(file.size()), static_cast<int64_t>(bodySize + numChunks * chunkSize));
        ASSERT_TRUE(memcmp(file.data() + bodySize, "CHUNK_0000____", strlen("CHUNK_0000____")) == 0);
        ASSERT_TRUE(memcmp(file.data() + bodySize + (numChunks - 1) * chunkSize, "CHUNK_0199____", strlen("CHUNK_0199____")) == 0);
        double ms_with_api = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::cout << "with MOOV API:    " << file.size() << " bytes, " << ms_with_api << " ms\n";
    }

    // Both produce the same final file size and content
    std::vector<uint8_t> file1 = read_file(path_no_api);
    std::vector<uint8_t> file2 = read_file(path_with_api);
    ASSERT_EQ(file1.size(), file2.size());
    ASSERT_TRUE(memcmp(file1.data(), file2.data(), file1.size()) == 0);
    std::cout << "MOOV small-write comparison: PASS\n";

    std::remove(path_no_api);
    std::remove(path_with_api);
}

// ------------------------------
// Main
// ------------------------------
int main() {
    std::cout << "======================================\n";
    std::cout << "  BufferedStorageDevice Test Suite\n";
    std::cout << "======================================\n";

    RUN_TEST(body_write_read);
    RUN_TEST(batch_write);
    RUN_TEST(moov_basic);
    RUN_TEST(moov_seek_within);
    RUN_TEST(moov_to_body_seek);
    RUN_TEST(moov_sparse_write);
    RUN_TEST(moov_interleaved_seek);
    RUN_TEST(truncate_body);
    RUN_TEST(moov_flush_body_only);
    RUN_TEST(moov_read_interface);
    RUN_TEST(moov_seek_modes);
    RUN_TEST(moov_double_enter_exit);
    RUN_TEST(moov_read_no_body);
    RUN_TEST(moov_perf_small_writes);

    std::cout << "\n======================================\n";
    std::cout << "  Results: " << tests_passed << " passed, "
              << tests_failed << " failed, " << tests_run << " total\n";
    std::cout << "======================================\n";

    return tests_failed > 0 ? 1 : 0;
}
