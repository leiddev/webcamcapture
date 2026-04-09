
/**
 * @file video_file_manager.cpp
 * @brief Video file manager implementation
 *
 * Manages video recording with automatic file segmentation, disk space
 * management, and loop recording capabilities.
 *
 * Key features:
 * - Automatic segment splitting by duration or file size
 * - Frame buffering during split transitions to prevent frame loss
 * - Disk space monitoring with configurable minimum free space
 * - Loop recording mode with automatic oldest file deletion
 * - Cross-platform support (Windows and POSIX)
 *
 * Split mechanism:
 * - Waits for keyframe before creating new file to ensure smooth playback
 * - Buffers non-keyframe frames during split condition (max 500 frames)
 * - Flushes buffered frames to previous segment when keyframe arrives
 *
 * Loop recording:
 * - Tracks total file count against configured maximum
 * - Automatically deletes oldest files when limit is reached
 * - Deletes files during recording to free space for current segment
 *
 * Thread safety:
 * - Mutex-protected buffer operations
 * - Atomic flags for split state management
 *
 * Usage example:
 *     VideoFileManager::Config config;
 *     config.format = WriterFormat::MP4;
 *     config.basePath = "./recordings";
 *     config.filenamePrefix = "camera";
 *     config.segment.maxDurationSec = 300;
 *     config.loop.enabled = true;
 *     config.loop.maxTotalFiles = 100;
 *
 *     VideoFileManager manager(config);
 *     manager.init("video", 1920, 1080, 30, sps, pps);
 *     manager.setRecording(true);
 *
 *     // Write frames...
 *     manager.writeFrame(frame);
 *
 *     manager.close();
 */

#include "video_file_manager.h"

#include <iostream>
#include <algorithm>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#endif

static bool ensureDirectoryExists(const std::string& path) {
#ifdef _WIN32
    if (path.empty()) {
        return true;
    }
    DWORD attrs = GetFileAttributesA(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return true;
    }
    if (CreateDirectoryA(path.c_str(), NULL) != 0) {
        return true;
    }
    DWORD err = GetLastError();
    if (err == ERROR_ALREADY_EXISTS) {
        return true;
    }
    size_t pos = path.find_last_of("/\\");
    if (pos != std::string::npos) {
        return ensureDirectoryExists(path.substr(0, pos));
    }
    return false;
#else
    struct stat st;
    if (stat(path.c_str(), &st) == 0) {
        return S_ISDIR(st.st_mode);
    }
    size_t pos = path.rfind('/');
    if (pos != std::string::npos && pos > 0) {
        if (!ensureDirectoryExists(path.substr(0, pos))) {
            return false;
        }
    }
    return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
#endif
}

// VideoWriterAdapter implementation
VideoWriterAdapter::VideoWriterAdapter(std::unique_ptr<VideoFileManager> manager)
    : manager_(std::move(manager)) {
}

VideoWriterAdapter::~VideoWriterAdapter() {
    close();
}

bool VideoWriterAdapter::init(const std::string& filename, int width, int height, int fps,
                               const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    if (!manager_) {
        return false;
    }

    return manager_->init(filename, width, height, fps, sps, pps);
}

bool VideoWriterAdapter::init(const std::string& filename, int width, int height, int fps,
                              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                              int audioSampleRate, int audioChannels, const std::vector<uint8_t>& audioAsc) {
    if (!manager_) {
        return false;
    }

    return manager_->init(filename, width, height, fps, sps, pps, audioSampleRate, audioChannels, audioAsc);
}

void VideoWriterAdapter::close() {
    if (manager_) {
        manager_->close();
    }
}

void VideoWriterAdapter::writeFrame(const H264Encoder::EncodedFrame& frame) {
    if (manager_) {
        manager_->writeFrame(frame);
    }
}

void VideoWriterAdapter::setRecording(bool recording) {
    if (manager_) {
        manager_->setRecording(recording);
    }
}

bool VideoWriterAdapter::isRecording() const {
    return manager_ && manager_->isRecording();
}

bool VideoWriterAdapter::isOpened() const {
    return manager_ && manager_->isOpened();
}

void VideoWriterAdapter::addAudioTrack(int sampleRate, int channels,
                                        const std::vector<uint8_t>& asc) {
    if (manager_) {
        manager_->addAudioTrack(sampleRate, channels, asc);
    }
}

void VideoWriterAdapter::writeAudioFrame(const AACFrame& frame) {
    if (manager_) {
        manager_->writeAudioFrame(frame);
    }
}

// VideoFileManager implementation
VideoFileManager::VideoFileManager(const Config& config)
    : config_(config), width_(0), height_(0), fps_(0),
      currentFileSize_(0), fileIndex_(0) {
}

VideoFileManager::~VideoFileManager() {
    close();
}

bool VideoFileManager::init(const std::string& filename, int width, int height, int fps,
                            const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    return init(filename, width, height, fps, sps, pps, 0, 0, {});
}

bool VideoFileManager::init(const std::string& filename, int width, int height, int fps,
                            const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                            int audioSampleRate, int audioChannels, const std::vector<uint8_t>& audioAsc) {
    if (isOpened_.load(std::memory_order_acquire)) {
        std::cerr << "VideoFileManager: Already initialized" << std::endl;
        return false;
    }

    config_.filenamePrefix = filename;
    width_ = width;
    height_ = height;
    fps_ = fps;
    sps_ = sps;
    pps_ = pps;

    audioSampleRate_ = audioSampleRate;
    audioChannels_ = audioChannels;
    audioAsc_ = audioAsc;

    // Ensure directory exists
    if (!config_.basePath.empty()) {
        ensureDirectoryExists(config_.basePath);
    }

    // Create first file
    if (!createNewFile()) {
        return false;
    }

    isRecording_.store(true, std::memory_order_release);
    isOpened_.store(true, std::memory_order_release);

    std::cout << "VideoFileManager: Initialized with format: "
              << (config_.format == WriterFormat::MP4 ? "MP4" : "MPEG-TS") << std::endl;
    std::cout << "  Base path: " << (config_.basePath.empty() ? "." : config_.basePath) << std::endl;
    std::cout << "  Filename prefix: " << config_.filenamePrefix << std::endl;
    std::cout << "  Max duration: " << (config_.segment.maxDurationSec > 0 ?
              std::to_string(config_.segment.maxDurationSec) + "s" : "unlimited") << std::endl;
    std::cout << "  Max file size: " << (config_.segment.maxFileSizeMB > 0 ?
              std::to_string(config_.segment.maxFileSizeMB) + "MB" : "unlimited") << std::endl;
    std::cout << "  Min free space: " << config_.disk.minFreeSpaceMB << "MB" << std::endl;
    std::cout << "  Loop mode: " << (config_.loop.enabled ? "enabled" : "disabled") << std::endl;
    if (config_.loop.enabled) {
        std::cout << "  Max total files: " << config_.loop.maxTotalFiles << std::endl;
    }
    std::cout << "  Available space: " << getAvailableSpaceMB() << "MB" << std::endl;

    return true;
}

void VideoFileManager::close() {
    if (!isOpened_.load(std::memory_order_acquire)) {
        return;
    }

    isRecording_.store(false, std::memory_order_release);

    closeCurrentFile();

    writer_.reset();
    isOpened_.store(false, std::memory_order_release);

    std::cout << "VideoFileManager: Closed" << std::endl;
}

void VideoFileManager::closeCurrentFile() {
    // Flush any buffered frames before closing
    if (!frameBuffer_.empty()) {
        flushBuffer();
    }
    if (writer_) {
        writer_->close();
        std::cout << "VideoFileManager: Closed file: " << currentFilename_ << std::endl;
        currentFilename_.clear();
    }
}

bool VideoFileManager::createNewFile() {
    // Close current file
    closeCurrentFile();

    // Check disk space
    if (!checkDiskSpace()) {
        std::cerr << "VideoFileManager: Insufficient disk space" << std::endl;
        return false;
    }

    // Loop overwrite mode: check if old files need to be deleted
    if (config_.loop.enabled) {
        while (shouldDeleteOldFiles()) {
            deleteOldestFile();
        }
    }

    // Generate new filename
    std::string filename = generateFilename();
    currentFilename_ = filename;

    // Build full path
    std::string fullPath = joinPath(config_.basePath, filename);

    // Create VideoWriter
    writer_ = VideoWriterFactory::create(config_.format);
    if (!writer_) {
        std::cerr << "VideoFileManager: Failed to create writer" << std::endl;
        return false;
    }

    if (!writer_->init(fullPath, width_, height_, fps_, sps_, pps_, audioSampleRate_, audioChannels_, audioAsc_)) {
        std::cerr << "VideoFileManager: Failed to init writer for: " << fullPath << std::endl;
        writer_.reset();
        return false;
    }

    // Reset state
    segmentStartTime_ = std::chrono::steady_clock::now();
    currentFileSize_ = 0;
    fileIndex_++;

    std::cout << "VideoFileManager: Created new file: " << fullPath << std::endl;

    return true;
}

void VideoFileManager::writeFrame(const H264Encoder::EncodedFrame& frame) {
    if (!isOpened_.load(std::memory_order_acquire) || !writer_) {
        return;
    }

    if (!isRecording_.load(std::memory_order_acquire)) {
        return;
    }

    // Check disk space
    if (!checkDiskSpace()) {
        // Space insufficient, try deleting old files
        if (config_.loop.enabled) {
            while (shouldDeleteOldFiles() && !checkDiskSpace()) {
                deleteOldestFile();
            }
        }
        if (!checkDiskSpace()) {
            std::cerr << "VideoFileManager: Disk space critical, dropping frame" << std::endl;
            return;
        }
    }

    // Check if split is needed
    bool needSplit = shouldSplitByTime() || shouldSplitBySize();

    if (needSplit && !pendingSplit_.load(std::memory_order_acquire)) {
        // First frame that triggers split condition
        if (frame.keyframe) {
            // Immediately create new file
            if (!createNewFile()) {
                std::cerr << "VideoFileManager: Failed to create new file" << std::endl;
                return;
            }
        } else {
            // Buffer this frame and wait for keyframe
            std::lock_guard<std::mutex> lock(mutex_);
            if (frameBuffer_.size() < MAX_BUFFER_SIZE) {
                frameBuffer_.push_back(frame);
            }
            pendingSplit_.store(true, std::memory_order_release);
            return;
        }
    } else if (pendingSplit_.load(std::memory_order_acquire)) {
        // Already in pending state, buffer frames until keyframe
        if (frame.keyframe) {
            // Keyframe arrived, flush buffer and create new file
            flushBuffer();
            if (!createNewFile()) {
                std::cerr << "VideoFileManager: Failed to create new file" << std::endl;
                return;
            }
            pendingSplit_.store(false, std::memory_order_release);
        } else {
            // Still waiting for keyframe, buffer the frame
            std::lock_guard<std::mutex> lock(mutex_);
            size_t bufferSize = frameBuffer_.size();
            if (bufferSize >= MAX_BUFFER_SIZE) {
                std::cerr << "VideoFileManager: Buffer full, dropping frame (buffered "
                          << bufferSize << " frames)" << std::endl;
                return;
            }
            if (bufferSize > MAX_BUFFER_SIZE * 3 / 4) {
                std::cerr << "VideoFileManager: Warning - buffer filling up ("
                          << bufferSize << "/" << MAX_BUFFER_SIZE << ")" << std::endl;
            }
            frameBuffer_.push_back(frame);
            return;
        }
    }

    // Write frame
    if (writer_ && writer_->isRecording()) {
        writer_->writeFrame(frame);
        currentFileSize_ += frame.size;
    }
}

void VideoFileManager::flushBuffer() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!writer_ || !writer_->isRecording()) {
        frameBuffer_.clear();
        return;
    }
    for (const auto& f : frameBuffer_) {
        writer_->writeFrame(f);
        currentFileSize_ += f.size;
    }
    frameBuffer_.clear();
}

bool VideoFileManager::isOpened() const {
    return isOpened_.load(std::memory_order_acquire) && writer_ && writer_->isOpened();
}

void VideoFileManager::setRecording(bool recording) {
    isRecording_.store(recording, std::memory_order_release);
    if (writer_) {
        writer_->setRecording(recording);
    }
}

void VideoFileManager::addAudioTrack(int sampleRate, int channels,
                                     const std::vector<uint8_t>& asc) {
    audioSampleRate_ = sampleRate;
    audioChannels_ = channels;
    audioAsc_ = asc;
    audioConfigured_ = true;

    if (writer_) {
        writer_->addAudioTrack(sampleRate, channels, asc);
    }
}

void VideoFileManager::writeAudioFrame(const AACFrame& frame) {
    if (!isOpened_.load(std::memory_order_acquire) || !writer_) {
        return;
    }
    if (!isRecording_.load(std::memory_order_acquire)) {
        return;
    }
    if (writer_->isRecording()) {
        writer_->writeAudioFrame(frame);
    }
}

bool VideoFileManager::shouldSplitByTime() const {
    if (config_.segment.maxDurationSec <= 0) {
        return false;
    }

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - segmentStartTime_).count();
    return elapsed >= config_.segment.maxDurationSec;
}

bool VideoFileManager::shouldSplitBySize() const {
    if (config_.segment.maxFileSizeMB <= 0) {
        return false;
    }

    int64_t maxSizeBytes = config_.segment.maxFileSizeMB * 1024 * 1024;
    return currentFileSize_ >= maxSizeBytes;
}

bool VideoFileManager::shouldDeleteOldFiles() const {
    if (!config_.loop.enabled) {
        return false;
    }

    if (config_.loop.maxTotalFiles <= 0) {
        return false;
    }

    std::vector<std::pair<std::string, std::time_t>> files;
    listRecordFiles(files);

    return static_cast<int>(files.size()) >= config_.loop.maxTotalFiles;
}

void VideoFileManager::deleteOldestFile() {
    std::vector<std::pair<std::string, std::time_t>> files;
    listRecordFiles(files);

    if (files.empty()) {
        return;
    }

    // Sort by modification time, oldest first
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.second < b.second; });

    const auto& oldest = files.front();
    std::string fullPath = joinPath(config_.basePath, oldest.first);

#ifdef _WIN32
    if (DeleteFileA(fullPath.c_str())) {
        std::cout << "VideoFileManager: Deleted oldest file: " << fullPath << std::endl;
    } else {
        std::cerr << "VideoFileManager: Failed to delete: " << fullPath << std::endl;
    }
#else
    if (unlink(fullPath.c_str()) == 0) {
        std::cout << "VideoFileManager: Deleted oldest file: " << fullPath << std::endl;
    } else {
        std::cerr << "VideoFileManager: Failed to delete: " << fullPath << std::endl;
    }
#endif
}

bool VideoFileManager::checkDiskSpace() const {
    int64_t availableMB = getAvailableSpaceMB();
    return availableMB >= config_.disk.minFreeSpaceMB;
}

int64_t VideoFileManager::getAvailableSpaceMB() const {
#ifdef _WIN32
    ULARGE_INTEGER freeBytesAvailable;
    ULARGE_INTEGER totalNumberOfBytes;
    ULARGE_INTEGER totalNumberOfFreeBytes;

    std::string path = config_.basePath.empty() ? "." : config_.basePath;

    if (GetDiskFreeSpaceExA(path.c_str(), &freeBytesAvailable, &totalNumberOfBytes, &totalNumberOfFreeBytes)) {
        return static_cast<int64_t>(freeBytesAvailable.QuadPart / (1024 * 1024));
    }
    return -1;
#else
    std::string path = config_.basePath.empty() ? "." : config_.basePath;
    struct statvfs stat;
    if (statvfs(path.c_str(), &stat) == 0) {
        return static_cast<int64_t>(stat.f_bavail * stat.f_frsize / (1024 * 1024));
    }
    return -1;
#endif
}

int64_t VideoFileManager::getDirectorySize() const {
    int64_t totalSize = 0;
    std::vector<std::pair<std::string, std::time_t>> files;
    listRecordFiles(files);

    for (const auto& file : files) {
        std::string fullPath = joinPath(config_.basePath, file.first);
#ifdef _WIN32
        WIN32_FILE_ATTRIBUTE_DATA attrs;
        if (GetFileAttributesExA(fullPath.c_str(), GetFileExInfoStandard, &attrs)) {
            LARGE_INTEGER size;
            size.HighPart = attrs.nFileSizeHigh;
            size.LowPart = attrs.nFileSizeLow;
            totalSize += size.QuadPart;
        }
#else
        struct stat st;
        if (stat(fullPath.c_str(), &st) == 0) {
            totalSize += st.st_size;
        }
#endif
    }

    return totalSize / (1024 * 1024);  // Return MB
}

std::string VideoFileManager::generateFilename() const {
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()) % 1000;

    std::tm* tm_info = localtime(&time_t_now);
    char buffer[64];
    strftime(buffer, sizeof(buffer), "%Y%m%d_%H%M%S", tm_info);

    std::string filename = config_.filenamePrefix + "_" + buffer + "_" + std::to_string(ms.count());

    // Add index if not first file or segmentation is needed
    if (fileIndex_ > 0) {
        filename += "_" + std::to_string(fileIndex_);
    }

    filename += getFileExtension();

    return filename;
}

void VideoFileManager::listRecordFiles(std::vector<std::pair<std::string, std::time_t>>& files) const {
    files.clear();

    std::string ext = getFileExtension();
    std::string path = config_.basePath.empty() ? "." : config_.basePath;

#ifdef _WIN32
    std::string searchPattern = joinPath(path, config_.filenamePrefix + "*" + ext);
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA(searchPattern.c_str(), &findData);

    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }

    do {
        if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            std::string filename(findData.cFileName);
            // Skip currently writing file
            if (filename != currentFilename_) {
                FILETIME ft = findData.ftLastWriteTime;
                std::time_t time = (std::time_t)((((uint64_t)ft.dwHighDateTime) << 32) | ft.dwLowDateTime);
                files.emplace_back(filename, time);
            }
        }
    } while (FindNextFileA(hFind, &findData));

    FindClose(hFind);
#else
    DIR* dir = opendir(path.c_str());
    if (!dir) {
        return;
    }

    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        std::string filename(entry->d_name);

        // Check extension
        if (filename.find(config_.filenamePrefix) != 0) {
            continue;
        }
        if (filename.length() <= ext.length()) {
            continue;
        }
        if (filename.substr(filename.length() - ext.length()) != ext) {
            continue;
        }

        // Skip currently writing file
        if (filename == currentFilename_) {
            continue;
        }

        std::string fullPath = joinPath(path, filename);
        struct stat st;
        if (stat(fullPath.c_str(), &st) == 0) {
            files.emplace_back(filename, st.st_mtime);
        }
    }

    closedir(dir);
#endif
}

std::string VideoFileManager::getFileExtension() const {
    return config_.format == WriterFormat::MP4 ? ".mp4" : ".ts";
}

std::string VideoFileManager::joinPath(const std::string& a, const std::string& b) const {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }

    char sep =
#ifdef _WIN32
        '\\';
#else
        '/';
#endif

    // Check if b is already an absolute path
    if (b[0] == sep || (b.length() >= 2 && b[1] == ':')) {
        return b;
    }

    // Check if a ends with separator
    if (a[a.length() - 1] == sep) {
        return a + b;
    }

    return a + sep + b;
}

int VideoFileManager::getFileCount() const {
    std::vector<std::pair<std::string, std::time_t>> files;
    listRecordFiles(files);
    return static_cast<int>(files.size());
}
