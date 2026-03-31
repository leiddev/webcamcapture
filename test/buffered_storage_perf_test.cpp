/**
 * @file buffered_storage_perf_test.cpp
 * @brief Performance test for BufferedStorageDevice
 *
 * Tests:
 * 1. Body phase write performance (system API vs batched BufferedStorage)
 * 2. MOOV phase finalization performance (many small writes vs single flush)
 * 3. Comparison of total I/O operations
 * 4. Write amplification analysis
 *
 * Test scenarios from report sections 7.2.2 and 7.2.3:
 * - Small file (500MB)
 * - Medium file (2GB)
 * - Large file (8GB)
 * - Extra large file (32GB)
 */

#include "buffered_storage.h"
#include "storage_device.h"

#include <cstdio>
#include <cstring>
#include <vector>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <chrono>
#include <string>
#include <memory>
#include <fstream>

// ============================================================================
// Platform-specific includes and definitions
// ============================================================================
#ifdef _WIN32
    #include <windows.h>
    #define FILE_HANDLE HANDLE
    #define FILE_INVALID INVALID_HANDLE_VALUE
    #define FILE_OPEN(path, forWrite) \
        CreateFileA(path, \
            forWrite ? (GENERIC_WRITE | GENERIC_READ) : GENERIC_READ, \
            FILE_SHARE_READ | FILE_SHARE_WRITE, \
            nullptr, \
            CREATE_ALWAYS, \
            FILE_ATTRIBUTE_NORMAL, \
            nullptr)
    #define FILE_WRITE(h, buf, size, written) \
        WriteFile(h, buf, static_cast<DWORD>(size), reinterpret_cast<LPDWORD>(written), nullptr)
    #define FILE_SEEK(h, offset, whence) \
        SetFilePointer(h, offset, nullptr, whence)
    #define FILE_CLOSE(h) CloseHandle(h)
    #define FILE_FLUSH(h) FlushFileBuffers(h)
#else
    #include <unistd.h>
    #include <fcntl.h>
    #include <sys/stat.h>
    #include <sys/types.h>
    #include <errno.h>
    #define FILE_HANDLE int
    #define FILE_INVALID (-1)
    #define FILE_OPEN(path, forWrite) \
        open(path, O_RDWR | O_CREAT | O_TRUNC, 0644)
    #define FILE_WRITE(h, buf, size, written) \
        ((*(written) = write(h, buf, size)) >= 0)
    #define FILE_SEEK(h, offset, whence) \
        lseek(h, offset, whence)
    #define FILE_CLOSE(h) close(h)
    #define FILE_FLUSH(h) fsync(h)
#endif

// ============================================================================
// Test configuration
// ============================================================================

struct TestConfig {
    std::string name;
    size_t fileSizeMB;           // Target file size in MB
    size_t frameSizeBytes;        // Average frame size
    size_t moovSizeKB;           // MOOV metadata size
    int    moovWriteCount;        // Number of MOOV write operations
    size_t batchSizeBytes;        // BufferedStorage batch size
};

static const std::vector<TestConfig> TEST_CONFIGS = {
    {"小文件 (500MB)",   500,   10 * 1024,      1024,   100,  512 * 1024},
    {"中文件 (2GB)",     2048,  10 * 1024,      4096,   200,  512 * 1024},
    {"大文件 (8GB)",      8192,  10 * 1024,     16384,   400,  512 * 1024},
    {"超大文件 (32GB)",   32768, 10 * 1024,     65536,   800,  512 * 1024},
};

// ============================================================================
// Test utilities
// ============================================================================

static std::string formatBytes(int64_t bytes) {
    std::ostringstream oss;
    if (bytes >= 1024LL * 1024 * 1024) {
        oss << std::fixed << std::setprecision(2) << (bytes / (1024.0 * 1024 * 1024)) << " GB";
    } else if (bytes >= 1024 * 1024) {
        oss << std::fixed << std::setprecision(2) << (bytes / (1024.0 * 1024)) << " MB";
    } else if (bytes >= 1024) {
        oss << std::fixed << std::setprecision(2) << (bytes / 1024.0) << " KB";
    } else {
        oss << bytes << " B";
    }
    return oss.str();
}

static std::string formatDuration(double ms) {
    std::ostringstream oss;
    if (ms >= 1000) {
        oss << std::fixed << std::setprecision(2) << (ms / 1000.0) << " s";
    } else if (ms >= 1) {
        oss << std::fixed << std::setprecision(2) << ms << " ms";
    } else {
        oss << std::fixed << std::setprecision(3) << ms << " ms";
    }
    return oss.str();
}

static void removeIfExists(const char* path) {
    std::remove(path);
}

static bool fileExists(const char* path) {
    std::ifstream f(path);
    return f.good();
}

static int64_t getFileSize(const char* path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.good()) return -1;
    return f.tellg();
}

// ============================================================================
// PerfResult structure
// ============================================================================

struct PerfResult {
    std::string testName;
    int64_t totalBytesWritten;
    int64_t bodyTimeMs;
    int64_t moovTimeMs;
    int64_t totalTimeMs;
    int bodyFlushCount;
    int moovFlushCount;
    int moovWriteCount;      // Number of MOOV write operations
    double bodyIops;
    double moovIops;
    double totalIops;
    double throughputMBps;
};

// ============================================================================
// Test 1: Body phase write - using system native API (no buffering)
// ============================================================================

static PerfResult testBodyWriteSystemAPI(
    const char* path,
    size_t totalSizeBytes,
    size_t frameSizeBytes)
{
    PerfResult result = {};
    result.testName = "逐帧写入 (系统API)";
    result.totalBytesWritten = totalSizeBytes;

    removeIfExists(path);

    auto start = std::chrono::high_resolution_clock::now();

    FILE_HANDLE hFile = FILE_OPEN(path, true);
    if (hFile == FILE_INVALID) {
        std::cerr << "Failed to open file: " << path << "\n";
        return result;
    }

    size_t framesWritten = 0;
    size_t bytesWritten = 0;
    int flushCount = 0;
    size_t bytesWrittenSys = 0;

    while (bytesWritten < totalSizeBytes) {
        size_t toWrite = std::min(frameSizeBytes, totalSizeBytes - bytesWritten);

        std::vector<uint8_t> frameData(toWrite);
        for (size_t i = 0; i < toWrite; i++) {
            frameData[i] = static_cast<uint8_t>((framesWritten + i) & 0xFF);
        }

        if (!FILE_WRITE(hFile, frameData.data(), toWrite, &bytesWrittenSys)) {
            std::cerr << "Write failed at byte " << bytesWritten << "\n";
            break;
        }

        bytesWritten += bytesWrittenSys;
        framesWritten++;

        // Simulate real-world: flush periodically to prevent data loss
        flushCount++;
        if (flushCount % 100 == 0) {
            FILE_FLUSH(hFile);
        }
    }

    FILE_FLUSH(hFile);
    FILE_CLOSE(hFile);

    auto end = std::chrono::high_resolution_clock::now();
    result.bodyTimeMs = std::chrono::duration<double, std::milli>(end - start).count();
    result.bodyFlushCount = flushCount;
    result.totalTimeMs = result.bodyTimeMs;

    return result;
}

// ============================================================================
// Test 2: Body phase write - with BufferedStorage batch buffering
// ============================================================================

static PerfResult testBodyWriteBatched(
    const char* path,
    size_t totalSizeBytes,
    size_t frameSizeBytes,
    size_t batchSizeBytes)
{
    PerfResult result = {};
    result.testName = "批量缓冲写入";
    result.totalBytesWritten = totalSizeBytes;

    removeIfExists(path);

    auto dev = std::make_unique<BufferedStorageDevice>(batchSizeBytes);
    if (!dev->open(path, true, true)) {
        std::cerr << "Failed to open file: " << path << "\n";
        return result;
    }

    size_t framesWritten = 0;
    size_t bytesWritten = 0;
    int64_t lastFlushSize = 0;

    auto start = std::chrono::high_resolution_clock::now();

    while (bytesWritten < totalSizeBytes) {
        size_t toWrite = std::min(frameSizeBytes, totalSizeBytes - bytesWritten);

        std::vector<uint8_t> frameData(toWrite);
        for (size_t i = 0; i < toWrite; i++) {
            frameData[i] = static_cast<uint8_t>((framesWritten + i) & 0xFF);
        }

        int64_t written = dev->write(frameData.data(), toWrite);
        if (written < 0) {
            std::cerr << "Write failed at byte " << bytesWritten << "\n";
            break;
        }

        bytesWritten += written;
        framesWritten++;
    }

    dev->flush();
    dev->close();

    auto end = std::chrono::high_resolution_clock::now();
    result.bodyTimeMs = std::chrono::duration<double, std::milli>(end - start).count();
    result.totalTimeMs = result.bodyTimeMs;
    result.bodyFlushCount = static_cast<int>(totalSizeBytes / batchSizeBytes) + 1;

    return result;
}

// ============================================================================
// Test 3: MOOV phase - without enter/exit API (no MOOV buffering)
// ============================================================================

static PerfResult testMoovNoBuffering(
    const char* path,
    size_t bodySizeBytes,
    size_t frameSizeBytes,
    size_t moovSizeBytes,
    int moovWriteCount,
    size_t batchSizeBytes)
{
    PerfResult result = {};
    result.testName = "MOOV 无缓冲 (逐次写入)";
    result.totalBytesWritten = bodySizeBytes + moovSizeBytes;
    result.moovWriteCount = moovWriteCount;

    removeIfExists(path);

    auto dev = std::make_unique<BufferedStorageDevice>(batchSizeBytes);
    if (!dev->open(path, true, true)) {
        std::cerr << "Failed to open file: " << path << "\n";
        return result;
    }

    auto bodyStart = std::chrono::high_resolution_clock::now();

    std::vector<uint8_t> bodyData(bodySizeBytes);
    for (size_t i = 0; i < bodySizeBytes; i++) {
        bodyData[i] = static_cast<uint8_t>(i & 0xFF);
    }
    dev->write(bodyData.data(), bodySizeBytes);
    dev->flush();
    auto bodyEndT = std::chrono::high_resolution_clock::now();
    result.bodyTimeMs = std::chrono::duration<double, std::milli>(bodyEndT - bodyStart).count();

    // Simulate MOOV writes WITHOUT enterMoovPhase/exitMoovPhase
    // This means each MOOV write triggers actual disk I/O
    int64_t bodyEnd = dev->size();

    auto moovStart = std::chrono::high_resolution_clock::now();

    for (int i = 0; i < moovWriteCount; i++) {
        size_t chunkSize = moovSizeBytes / moovWriteCount;
        size_t offset = i * chunkSize;

        // Seek to MOOV position
        dev->seek(bodyEnd + offset, SEEK_SET);

        // Write MOOV chunk
        std::vector<uint8_t> chunk(chunkSize);
        for (size_t j = 0; j < chunkSize; j++) {
            chunk[j] = static_cast<uint8_t>(i + j);
        }
        dev->write(chunk.data(), chunkSize);

        // In real-world without MOOV API, we might flush each chunk
        dev->flush();
    }

    auto moovEnd = std::chrono::high_resolution_clock::now();
    result.moovTimeMs = std::chrono::duration<double, std::milli>(moovEnd - moovStart).count();

    dev->close();

    auto totalEnd = std::chrono::high_resolution_clock::now();
    result.totalTimeMs = std::chrono::duration<double, std::milli>(totalEnd - bodyStart).count();
    result.moovFlushCount = moovWriteCount;  // Each write triggers a flush

    return result;
}

// ============================================================================
// Test 4: MOOV phase - with enter/exit API (optimized)
// ============================================================================

static PerfResult testMoovWithBuffering(
    const char* path,
    size_t bodySizeBytes,
    size_t frameSizeBytes,
    size_t moovSizeBytes,
    int moovWriteCount,
    size_t batchSizeBytes)
{
    PerfResult result = {};
    result.testName = "MOOV 内存缓冲 (两阶段模型)";
    result.totalBytesWritten = bodySizeBytes + moovSizeBytes;
    result.moovWriteCount = moovWriteCount;

    removeIfExists(path);

    auto dev = std::make_unique<BufferedStorageDevice>(batchSizeBytes);
    if (!dev->open(path, true, true)) {
        std::cerr << "Failed to open file: " << path << "\n";
        return result;
    }

    auto totalStart = std::chrono::high_resolution_clock::now();

    // Write body data
    std::vector<uint8_t> bodyData(bodySizeBytes);
    for (size_t i = 0; i < bodySizeBytes; i++) {
        bodyData[i] = static_cast<uint8_t>(i & 0xFF);
    }

    auto bodyStart = std::chrono::high_resolution_clock::now();
    dev->write(bodyData.data(), bodySizeBytes);
    dev->flush();
    auto bodyEnd = std::chrono::high_resolution_clock::now();
    result.bodyTimeMs = std::chrono::duration<double, std::milli>(bodyEnd - bodyStart).count();

    int64_t bodyEndPos = dev->size();

    auto moovStart = std::chrono::high_resolution_clock::now();

    // Enter MOOV phase - all subsequent writes are buffered in memory
    dev->enterMoovPhase();


    // Simulate MOOV writes WITH enterMoovPhase/exitMoovPhase
    // All writes are buffered in moovBuffer_, no disk I/O until exit
    for (int i = 0; i < moovWriteCount; i++) {
        size_t chunkSize = moovSizeBytes / moovWriteCount;
        size_t offset = i * chunkSize;

        // Seek to MOOV position (this is a virtual seek in moovBuffer_)
        dev->seek(bodyEndPos + offset, SEEK_SET);

        // Write MOOV chunk (goes directly to moovBuffer_, no disk I/O)
        std::vector<uint8_t> chunk(chunkSize);
        for (size_t j = 0; j < chunkSize; j++) {
            chunk[j] = static_cast<uint8_t>(i + j);
        }
        dev->write(chunk.data(), chunkSize);
    }

    // Exit MOOV phase - ALL buffered MOOV data written in ONE disk I/O
    dev->exitMoovPhase();

    auto moovEnd = std::chrono::high_resolution_clock::now();
    result.moovTimeMs = std::chrono::duration<double, std::milli>(moovEnd - moovStart).count();

    dev->close();

    auto totalEnd = std::chrono::high_resolution_clock::now();
    result.totalTimeMs = std::chrono::duration<double, std::milli>(totalEnd - totalStart).count();
    result.moovFlushCount = 1;  // Only ONE flush for all MOOV data

    return result;
}

// ============================================================================
// Test 5: Complete recording simulation - using system API (no optimization)
// ============================================================================

static PerfResult testCompleteRecordingSystemAPI(
    const char* path,
    size_t totalSizeBytes,
    size_t frameSizeBytes,
    size_t moovSizeBytes,
    int moovWriteCount)
{
    PerfResult result = {};
    result.testName = "完整录制 (系统API无优化)";
    result.totalBytesWritten = totalSizeBytes + moovSizeBytes;
    result.moovWriteCount = moovWriteCount;

    removeIfExists(path);

    auto start = std::chrono::high_resolution_clock::now();

    FILE_HANDLE hFile = FILE_OPEN(path, true);
    if (hFile == FILE_INVALID) {
        std::cerr << "Failed to open file: " << path << "\n";
        return result;
    }

    auto bodyStart = std::chrono::high_resolution_clock::now();

    // Phase 1: Recording (Body) - frame by frame with system API
    size_t bodySize = totalSizeBytes;
    size_t framesWritten = 0;
    size_t bytesWritten = 0;
    int bodyFlushCount = 0;
    size_t bytesWrittenSys = 0;

    while (bytesWritten < bodySize) {
        size_t toWrite = std::min(frameSizeBytes, bodySize - bytesWritten);
        std::vector<uint8_t> frameData(toWrite);
        for (size_t i = 0; i < toWrite; i++) {
            frameData[i] = static_cast<uint8_t>((framesWritten + i) & 0xFF);
        }
        FILE_WRITE(hFile, frameData.data(), toWrite, &bytesWrittenSys);
        bytesWritten += bytesWrittenSys;
        framesWritten++;

        // Flush periodically
        bodyFlushCount++;
        if (bodyFlushCount % 100 == 0) {
            FILE_FLUSH(hFile);
        }
    }
    FILE_FLUSH(hFile);

    auto bodyEndT = std::chrono::high_resolution_clock::now();
    result.bodyTimeMs = std::chrono::duration<double, std::milli>(bodyEndT - bodyStart).count();

    int64_t bodyEndPos = FILE_SEEK(hFile, 0, SEEK_CUR);

    // Phase 2: Finalization (MOOV) - without optimization (no buffering)
    int moovFlushCount = 0;

    auto moovStart = std::chrono::high_resolution_clock::now();

    for (int i = 0; i < moovWriteCount; i++) {
        size_t chunkSize = moovSizeBytes / moovWriteCount;
        FILE_SEEK(hFile, bodyEndPos + i * chunkSize, SEEK_SET);
        std::vector<uint8_t> chunk(chunkSize);
        for (size_t j = 0; j < chunkSize; j++) {
            chunk[j] = static_cast<uint8_t>(i + j);
        }
        FILE_WRITE(hFile, chunk.data(), chunkSize, &bytesWrittenSys);
        FILE_FLUSH(hFile);  // Each MOOV write triggers flush
        moovFlushCount++;
    }

    FILE_FLUSH(hFile);
    FILE_CLOSE(hFile);

    auto moovEnd = std::chrono::high_resolution_clock::now();
    result.moovTimeMs = std::chrono::duration<double, std::milli>(moovEnd - moovStart).count();

    auto end = std::chrono::high_resolution_clock::now();
    result.totalTimeMs = std::chrono::duration<double, std::milli>(end - start).count();
    result.bodyFlushCount = bodyFlushCount;
    result.moovFlushCount = moovFlushCount;

    return result;
}

// ============================================================================
// Test 6: Complete recording simulation - with BufferedStorage optimization
// ============================================================================

static PerfResult testCompleteRecordingOptimized(
    const char* path,
    size_t totalSizeBytes,
    size_t frameSizeBytes,
    size_t moovSizeBytes,
    int moovWriteCount,
    size_t batchSizeBytes)
{
    PerfResult result = {};
    result.testName = "完整录制 (两阶段优化)";
    result.totalBytesWritten = totalSizeBytes + moovSizeBytes;
    result.moovWriteCount = moovWriteCount;

    removeIfExists(path);

    auto dev = std::make_unique<BufferedStorageDevice>(batchSizeBytes);
    if (!dev->open(path, true, true)) {
        std::cerr << "Failed to open file: " << path << "\n";
        return result;
    }

    auto start = std::chrono::high_resolution_clock::now();

    // Phase 1: Recording (Body) - with batch buffering
    size_t bodySize = totalSizeBytes;
    size_t framesWritten = 0;
    size_t bytesWritten = 0;

    auto bodyStart = std::chrono::high_resolution_clock::now();

    while (bytesWritten < bodySize) {
        size_t toWrite = std::min(frameSizeBytes, bodySize - bytesWritten);
        std::vector<uint8_t> frameData(toWrite);
        for (size_t i = 0; i < toWrite; i++) {
            frameData[i] = static_cast<uint8_t>((framesWritten + i) & 0xFF);
        }
        dev->write(frameData.data(), toWrite);
        bytesWritten += toWrite;
        framesWritten++;
    }
    dev->flush();

    auto bodyEndT = std::chrono::high_resolution_clock::now();
    result.bodyTimeMs = std::chrono::duration<double, std::milli>(bodyEndT - bodyStart).count();

    int64_t bodyEnd = dev->size();

    auto moovStart = std::chrono::high_resolution_clock::now();

    // Phase 2: Finalization (MOOV) - with two-phase model
    dev->enterMoovPhase();

    for (int i = 0; i < moovWriteCount; i++) {
        size_t chunkSize = moovSizeBytes / moovWriteCount;
        dev->seek(bodyEnd + i * chunkSize, SEEK_SET);
        std::vector<uint8_t> chunk(chunkSize);
        for (size_t j = 0; j < chunkSize; j++) {
            chunk[j] = static_cast<uint8_t>(i + j);
        }
        dev->write(chunk.data(), chunkSize);
        // No flush here - all buffered until exitMoovPhase
    }

    dev->exitMoovPhase();  // Single I/O for all MOOV data

    dev->close();

    auto moovEnd = std::chrono::high_resolution_clock::now();
    result.moovTimeMs = std::chrono::duration<double, std::milli>(moovEnd - moovStart).count();

    auto end = std::chrono::high_resolution_clock::now();
    result.totalTimeMs = std::chrono::duration<double, std::milli>(end - start).count();
    result.bodyFlushCount = static_cast<int>(bodySize / batchSizeBytes) + 1;
    result.moovFlushCount = 1;  // Only ONE flush for all MOOV data

    return result;
}

// ============================================================================
// Print results
// ============================================================================

static void printPerfResult(const PerfResult& result) {
    std::cout << "  测试名称:       " << result.testName << "\n";
    std::cout << "  写入总量:       " << formatBytes(result.totalBytesWritten) << "\n";
    std::cout << "  Body 耗时:     " << formatDuration(result.bodyTimeMs) << "\n";
    std::cout << "  MOOV 耗时:     " << formatDuration(result.moovTimeMs) << "\n";
    std::cout << "  总耗时:        " << formatDuration(result.totalTimeMs) << "\n";
    std::cout << "  Body flush:   " << result.bodyFlushCount << " 次\n";
    std::cout << "  MOOV flush:   " << result.moovFlushCount << " 次\n";

    if (result.totalTimeMs > 0) {
        double throughput = result.totalBytesWritten / (1024.0 * 1024.0) / (result.totalTimeMs / 1000.0);
        std::cout << "  吞吐量:        " << std::fixed << std::setprecision(2) << throughput << " MB/s\n";
    }
    std::cout << "\n";
}

static void printComparisonHeader() {
    std::cout << "\n";
    std::cout << "================================================================================\n";
    std::cout << "                          性能测试结果对比\n";
    std::cout << "================================================================================\n";
    std::cout << "\n";
}

static void printTableHeader() {
    std::cout << std::left
              << std::setw(16) << "测试场景"
              << std::setw(14) << "Body耗时"
              << std::setw(14) << "MOOV耗时"
              << std::setw(14) << "总耗时"
              << std::setw(12) << "Body flush"
              << std::setw(12) << "MOOV flush"
              << std::setw(12) << "加速比"
              << "\n";
    std::cout << std::string(94, '-') << "\n";
}

static void printTableRow(const PerfResult& result, double speedup = 1.0) {
    std::cout << std::left
              << std::setw(16) << result.testName
              << std::setw(14) << formatDuration(result.bodyTimeMs)
              << std::setw(14) << formatDuration(result.moovTimeMs)
              << std::setw(14) << formatDuration(result.totalTimeMs)
              << std::setw(12) << result.bodyFlushCount
              << std::setw(12) << result.moovFlushCount
              << std::setw(11) << std::fixed << std::setprecision(2) << speedup << "x"
              << "\n";
}

// ============================================================================
// Run all tests for a configuration
// ============================================================================

static void runTestsForConfig(const TestConfig& config) {
    std::cout << "\n";
    std::cout << "################################################################################\n";
    std::cout << "# 测试配置: " << config.name << "\n";
    std::cout << "# - 文件大小: " << config.fileSizeMB << " MB\n";
    std::cout << "# - 帧大小: " << formatBytes(config.frameSizeBytes) << "\n";
    std::cout << "# - 预估帧数: " << (config.fileSizeMB * 1024 / (config.frameSizeBytes / 1024)) << "\n";
    std::cout << "# - MOOV 大小: " << formatBytes(config.moovSizeKB * 1024) << "\n";
    std::cout << "# - MOOV 写入次数: " << config.moovWriteCount << "\n";
    std::cout << "# - 批缓冲大小: " << formatBytes(config.batchSizeBytes) << "\n";
    std::cout << "################################################################################\n";

    size_t bodySizeBytes = config.fileSizeMB * 1024 * 1024;
    size_t moovSizeBytes = config.moovSizeKB * 1024;

    std::vector<PerfResult> results;

    // Test 1: Complete recording with system API (no optimization)
    std::string path1 = "test_perf_sysapi_" + std::to_string(config.fileSizeMB) + "MB.bin";
    PerfResult r1 = testCompleteRecordingSystemAPI(
        path1.c_str(), bodySizeBytes, config.frameSizeBytes,
        moovSizeBytes, config.moovWriteCount);
    results.push_back(r1);

    // Test 2: Complete recording with BufferedStorage (two-phase optimization)
    std::string path2 = "test_perf_opt_" + std::to_string(config.fileSizeMB) + "MB.bin";
    PerfResult r2 = testCompleteRecordingOptimized(
        path2.c_str(), bodySizeBytes, config.frameSizeBytes,
        moovSizeBytes, config.moovWriteCount, config.batchSizeBytes);
    results.push_back(r2);

    // Print comparison
    printComparisonHeader();
    printTableHeader();

    double speedup = 1.0;
    if (r2.totalTimeMs > 0) {
        speedup = static_cast<double>(r1.totalTimeMs) / r2.totalTimeMs;
    }
    printTableRow(r1, 1.0);
    printTableRow(r2, speedup);

    std::cout << "\n详细结果:\n";
    std::cout << "\n[系统API无优化] ";
    printPerfResult(r1);

    std::cout << "[两阶段优化] ";
    printPerfResult(r2);

    std::cout << "[性能提升]\n";
    std::cout << "  - 总耗时减少: " << std::fixed << std::setprecision(2)
              << ((r1.totalTimeMs - r2.totalTimeMs) / r1.totalTimeMs * 100) << "%\n";
    std::cout << "  - 加速比: " << std::fixed << std::setprecision(2) << speedup << "x\n";
    std::cout << "  - MOOV flush 减少: " << r1.moovFlushCount << " -> " << r2.moovFlushCount
              << " (减少 " << (r1.moovFlushCount - r2.moovFlushCount) << " 次)\n";

    // Cleanup
    removeIfExists(path1.c_str());
    removeIfExists(path2.c_str());
}

// ============================================================================
// Run specific benchmark tests
// ============================================================================

static void runBodyWriteBenchmark() {
    std::cout << "\n";
    std::cout << "################################################################################\n";
    std::cout << "# 测试 1: Body 写入性能对比 (系统API vs 批量缓冲)\n";
    std::cout << "################################################################################\n";

    size_t fileSize = 100 * 1024 * 1024;  // 100MB for faster testing
    size_t frameSize = 10 * 1024;  // 10KB per frame
    size_t batchSize = 512 * 1024;  // 512KB batch

    std::vector<PerfResult> results;

    // Test 1: System API (no buffering)
    PerfResult r1 = testBodyWriteSystemAPI(
        "test_body_sysapi.bin",
        fileSize, frameSize);
    results.push_back(r1);

    // Test 2: BufferedStorage (batched)
    PerfResult r2 = testBodyWriteBatched(
        "test_body_batched.bin",
        fileSize, frameSize, batchSize);
    results.push_back(r2);

    std::cout << "\n[系统API无缓冲] ";
    printPerfResult(r1);

    std::cout << "[BufferedStorage批量缓冲] ";
    printPerfResult(r2);

    double speedup = r1.bodyTimeMs / r2.bodyTimeMs;
    std::cout << "[性能提升] Body 阶段加速比: " << std::fixed << std::setprecision(2) << speedup << "x\n";

    removeIfExists("test_body_sysapi.bin");
    removeIfExists("test_body_batched.bin");
}

static void runMoovBenchmark() {
    std::cout << "\n";
    std::cout << "################################################################################\n";
    std::cout << "# 测试 2: MOOV 最终化性能对比 (无缓冲 vs 两阶段模型)\n";
    std::cout << "################################################################################\n";

    size_t bodySize = 100 * 1024 * 1024;  // 100MB body
    size_t frameSize = 10 * 1024;  // 10KB frame (for reference)
    size_t moovSize = 2 * 1024 * 1024;  // 2MB MOOV
    int moovWrites = 200;
    size_t batchSize = 512 * 1024;

    std::vector<PerfResult> results;

    // Test 1: MOOV without buffering
    PerfResult r1 = testMoovNoBuffering(
        "test_moov_no_buffer.bin",
        bodySize, frameSize, moovSize, moovWrites, batchSize);
    results.push_back(r1);

    // Test 2: MOOV with two-phase model
    PerfResult r2 = testMoovWithBuffering(
        "test_moov_buffered.bin",
        bodySize, frameSize, moovSize, moovWrites, batchSize);
    results.push_back(r2);

    std::cout << "\n[MOOV 无缓冲] ";
    printPerfResult(r1);

    std::cout << "[MOOV 两阶段模型] ";
    printPerfResult(r2);

    double speedup = r1.moovTimeMs / r2.moovTimeMs;
    std::cout << "[性能提升] MOOV 阶段加速比: " << std::fixed << std::setprecision(2) << speedup << "x\n";
    std::cout << "[I/O 优化] flush 次数从 " << r1.moovFlushCount << " 降至 " << r2.moovFlushCount << " (减少 "
              << (r1.moovFlushCount - r2.moovFlushCount) << " 次, "
              << std::fixed << std::setprecision(1)
              << (100.0 * (r1.moovFlushCount - r2.moovFlushCount) / r1.moovFlushCount) << "%)\n";

    removeIfExists("test_moov_no_buffer.bin");
    removeIfExists("test_moov_buffered.bin");
}

static void runIoOperationCountTest() {
    std::cout << "\n";
    std::cout << "################################################################################\n";
    std::cout << "# 测试 3: I/O 操作次数理论计算\n";
    std::cout << "################################################################################\n";

    // Based on report section 7.1.1
    std::cout << "\n";
    std::cout << "理论计算参数:\n";
    std::cout << "  - 视频大小: 4 GB (4,294,967,296 bytes)\n";
    std::cout << "  - 平均帧大小: 10 KB\n";
    std::cout << "  - 总帧数: 400,000 帧\n";
    std::cout << "  - 批缓冲大小: 512 KB\n";
    std::cout << "  - MOOV 大小: 20 MB\n";
    std::cout << "  - MOOV 写入次数: 200 次\n";
    std::cout << "\n";

    // Calculate
    size_t videoSize = 4LL * 1024 * 1024 * 1024;
    size_t frameSize = 10 * 1024;
    size_t batchSize = 512 * 1024;
    size_t moovSize = 20 * 1024 * 1024;
    int moovWrites = 200;

    size_t totalFrames = videoSize / frameSize;
    size_t bodyFlushesBatched = videoSize / batchSize + 1;
    size_t bodyFlushesFrameByFrame = totalFrames;  // Worst case: flush every frame

    std::cout << "┌─────────────────────────────────────────────────────────────────────┐\n";
    std::cout << "│                      I/O 操作次数对比                                  │\n";
    std::cout << "├─────────────────────────────────┬───────────────────────────────────┤\n";
    std::cout << "│              优化前              │              优化后                │\n";
    std::cout << "├─────────────────────────────────┼───────────────────────────────────┤\n";
    std::cout << "│ Body 阶段:                       │ Body 阶段:                        │\n";
    std::cout << "│   每帧一次 seek + write         │ 帧数据写入内存缓冲                 │\n";
    std::cout << "│   N_body = " << std::setw(10) << totalFrames << "            │   buffer 满时 flush:                │\n";
    std::cout << "│                                   │   N_body = " << std::setw(10) << bodyFlushesBatched << "              │\n";
    std::cout << "├─────────────────────────────────┼───────────────────────────────────┤\n";
    std::cout << "│ MOOV 阶段:                       │ MOOV 阶段:                        │\n";
    std::cout << "│   N_moov = " << std::setw(10) << moovWrites << "             │   N_moov = 1 (合并为1次)            │\n";
    std::cout << "│   (每次独立 seek+write)         │ (exitMoovPhase 时一次写出)        │\n";
    std::cout << "├─────────────────────────────────┼───────────────────────────────────┤\n";
    std::cout << "│ 总 I/O 次数:                     │ 总 I/O 次数:                      │\n";
    std::cout << "│   N_before = " << std::setw(8) << (totalFrames + moovWrites) << "           │   N_after = " << std::setw(8) << (bodyFlushesBatched + 1) << "                │\n";
    std::cout << "├─────────────────────────────────┴───────────────────────────────────┤\n";
    std::cout << "│ I/O 减少: " << std::fixed << std::setprecision(1)
              << std::setw(6) << (100.0 * (totalFrames + moovWrites - bodyFlushesBatched - 1) / (totalFrames + moovWrites)) << "%                              │\n";
    std::cout << "└─────────────────────────────────────────────────────────────────────┘\n";
    std::cout << "\n";

    // Calculate theoretical time
    double seekTime = 0.5;  // ms
    double randomWriteSpeed = 20.0;  // MB/s
    double sequentialWriteSpeed = 100.0;  // MB/s

    double bodyTimeBefore = totalFrames * (seekTime + frameSize / randomWriteSpeed / 1024.0);
    double bodyTimeAfter = bodyFlushesBatched * (seekTime + batchSize / sequentialWriteSpeed / 1024.0);

    double moovTimeBefore = moovWrites * (seekTime + (moovSize / moovWrites) / randomWriteSpeed / 1024.0);
    double moovTimeAfter = seekTime + moovSize / sequentialWriteSpeed / 1024.0;

    std::cout << "┌─────────────────────────────────────────────────────────────────────┐\n";
    std::cout << "│                      理论耗时对比 (4GB 视频)                          │\n";
    std::cout << "├─────────────────────────────────┬───────────────────────────────────┤\n";
    std::cout << "│              优化前              │              优化后                │\n";
    std::cout << "├─────────────────────────────────┼───────────────────────────────────┤\n";
    std::cout << "│ Body 写入: " << std::setw(10) << std::fixed << std::setprecision(0) << bodyTimeBefore << " ms       │ Body 写入: " << std::setw(10) << bodyTimeAfter << " ms           │\n";
    std::cout << "│ MOOV 最终化: " << std::setw(8) << moovTimeBefore << " ms       │ MOOV 最终化: " << std::setw(8) << moovTimeAfter << " ms           │\n";
    std::cout << "├─────────────────────────────────┼───────────────────────────────────┤\n";
    std::cout << "│ 总耗时: " << std::setw(12) << (bodyTimeBefore + moovTimeBefore) << " ms       │ 总耗时: " << std::setw(12) << (bodyTimeAfter + moovTimeAfter) << " ms           │\n";
    std::cout << "├─────────────────────────────────┴───────────────────────────────────┤\n";
    double totalSpeedup = (bodyTimeBefore + moovTimeBefore) / (bodyTimeAfter + moovTimeAfter);
    std::cout << "│ 总体加速比: " << std::setw(8) << std::fixed << std::setprecision(1) << totalSpeedup << "x                                            │\n";
    std::cout << "└─────────────────────────────────────────────────────────────────────┘\n";
}

// ============================================================================
// Main
// ============================================================================

static void printUsage(const char* progName) {
    std::cout << "\n用法: " << progName << " [选项]\n";
    std::cout << "\n选项:\n";
    std::cout << "  --all           运行所有测试 (默认)\n";
    std::cout << "  --body          仅测试 Body 写入性能\n";
    std::cout << "  --moov          仅测试 MOOV 最终化性能\n";
    std::cout << "  --io-count      仅运行 I/O 操作次数理论计算\n";
    std::cout << "  --quick         快速测试 (使用小文件)\n";
    std::cout << "  --full          完整测试 (包含大文件测试)\n";
    std::cout << "  --help          显示此帮助信息\n";
    std::cout << "\n";
}

int main(int argc, char* argv[]) {
    std::cout << "================================================================================\n";
    std::cout << "            BufferedStorageDevice 性能测试程序\n";
    std::cout << "================================================================================\n";
    std::cout << "\n测试目标:\n";
    std::cout << "  1. 验证两阶段写入模型的性能优势\n";
    std::cout << "  2. 对比优化前后的 I/O 操作次数\n";
    std::cout << "  3. 测量 Body 和 MOOV 各阶段的耗时分布\n";
    std::cout << "  4. 评估写入吞吐量改善\n";
    std::cout << "\n";

    // Parse arguments
    bool runBody = true;
    bool runMoov = true;
    bool runIoCount = true;
    bool quickMode = false;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--all") {
            runBody = runMoov = runIoCount = true;
        } else if (arg == "--body") {
            runBody = true; runMoov = false; runIoCount = false;
        } else if (arg == "--moov") {
            runBody = false; runMoov = true; runIoCount = false;
        } else if (arg == "--io-count") {
            runBody = false; runMoov = false; runIoCount = true;
        } else if (arg == "--quick") {
            quickMode = true;
        } else if (arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
    }

    // Print test environment
    std::cout << "测试环境:\n";
#ifdef _WIN32
      std::cout << "  - 操作系统: " << "Windows\n";
#elif __linux__
      std::cout << "  - 操作系统: " << "Linux\n";
#elif __APPLE__
      std::cout << "  - 操作系统: " << "macOS\n";
#else
      std::cout << "  - 操作系统: " << "Unknown\n";
#endif
    std::cout << "  - 批缓冲大小: 512 KB\n";
    //std::cout << "  - 测试模式: " << (quickMode ? "快速测试" : "标准测试") << "\n";
    std::cout << "\n";

    // Run tests
    if (runIoCount) {
        runIoOperationCountTest();
    }

    if (runBody) {
        runBodyWriteBenchmark();
    }

    if (runMoov) {
        runMoovBenchmark();
    }

    // Run full config tests if not in quick mode
    if (!quickMode) {
        std::cout << "\n";
        std::cout << "################################################################################\n";
        std::cout << "# 测试 4: 不同文件大小场景测试\n";
        std::cout << "################################################################################\n";

        for (const auto& config : TEST_CONFIGS) {
            runTestsForConfig(config);
        }
    }

    // Summary
    std::cout << "\n";
    std::cout << "================================================================================\n";
    std::cout << "                           测试完成\n";
    std::cout << "================================================================================\n";
    std::cout << "\n结论要点:\n";
    std::cout << "  1. Body 阶段: 批量缓冲显著减少 I/O 次数\n";
    std::cout << "  2. MOOV 阶段: 两阶段模型将 N 次 flush 减少为 1 次\n";
    std::cout << "  3. 总体加速比: 预期 5-10x (取决于存储介质特性)\n";
    std::cout << "  4. I/O 减少: 预期 >95%\n";
    std::cout << "\n";

    return 0;
}
