#ifndef VIDEO_FILE_MANAGER_H
#define VIDEO_FILE_MANAGER_H

#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <chrono>
#include <ctime>

#include "video_writer.h"
#include "video_writer_factory.h"

class VideoFileManager {
public:
    struct SegmentConfig {
        int maxDurationSec = 300;        // Max duration per file in seconds, 0 = unlimited
        int maxFileSizeMB = 128;         // Max size per file in MB, 0 = unlimited
        int maxFiles = 0;                // Max number of files, 0 = unlimited
    };

    struct DiskConfig {
        int64_t minFreeSpaceMB = 500;     // Min free space to preserve in MB
        int64_t preallocSpaceMB = 0;      // Preallocate space in MB, 0 = no preallocation
    };

    struct LoopConfig {
        bool enabled = false;             // Enable loop overwrite mode
        int maxTotalFiles = 100;          // Max files to keep in loop mode
    };

    struct Config {
        WriterFormat format = WriterFormat::MP4;
        std::string basePath;             // Directory for storing video files
        std::string filenamePrefix;       // Filename prefix
        SegmentConfig segment;
        DiskConfig disk;
        LoopConfig loop;
    };

    explicit VideoFileManager(const Config& config);
    ~VideoFileManager();

    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps);
    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
              int audioSampleRate, int audioChannels, const std::vector<uint8_t>& audioAsc);
    void close();

    void writeFrame(const H264Encoder::EncodedFrame& frame);
    bool isRecording() const { return isRecording_.load(std::memory_order_acquire); }
    bool isOpened() const;

    void setRecording(bool recording);

    int getFileCount() const;

    void addAudioTrack(int sampleRate, int channels,
                       const std::vector<uint8_t>& asc);
    void writeAudioFrame(const AACFrame& frame);

private:
    bool createNewFile();
    void closeCurrentFile();
    bool shouldSplitByTime() const;
    bool shouldSplitBySize() const;
    bool shouldDeleteOldFiles() const;
    void deleteOldestFile();
    bool checkDiskSpace() const;
    int64_t getAvailableSpaceMB() const;
    int64_t getDirectorySize() const;
    std::string generateFilename() const;
    void listRecordFiles(std::vector<std::pair<std::string, std::time_t>>& files) const;
    std::string getFileExtension() const;
    std::string joinPath(const std::string& a, const std::string& b) const;
    void flushBuffer();
    
    Config config_;
    std::unique_ptr<VideoWriter> writer_;
    std::string currentFilename_;
    
    std::atomic<bool> isRecording_{false};
    std::atomic<bool> isOpened_{false};
    
    int width_ = 0;
    int height_ = 0;
    int fps_ = 0;
    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
    
    std::chrono::steady_clock::time_point segmentStartTime_;
    int64_t currentFileSize_ = 0;
    int fileIndex_ = 0;

    // Audio track info (stored so it can be re-added when creating new files)
    int audioSampleRate_ = 0;
    int audioChannels_ = 0;
    std::vector<uint8_t> audioAsc_;
    bool audioConfigured_ = false;

    // Frame buffering for split operation
    std::atomic<bool> pendingSplit_{false};
    std::vector<H264Encoder::EncodedFrame> frameBuffer_;
    static constexpr size_t MAX_BUFFER_SIZE = 500;

    mutable std::mutex mutex_;
};

class VideoWriterAdapter : public VideoWriter {
public:
    explicit VideoWriterAdapter(std::unique_ptr<VideoFileManager> manager);
    ~VideoWriterAdapter() override;

    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) override;
    bool init(const std::string& filename, int width, int height, int fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
              int audioSampleRate, int audioChannels, const std::vector<uint8_t>& audioAsc) override;
    void close() override;
    void writeFrame(const H264Encoder::EncodedFrame& frame) override;
    void setRecording(bool recording) override;
    bool isRecording() const override;
    bool isOpened() const override;

    void addAudioTrack(int sampleRate, int channels,
                       const std::vector<uint8_t>& asc) override;
    void writeAudioFrame(const AACFrame& frame) override;

private:
    std::unique_ptr<VideoFileManager> manager_;
};

#endif // VIDEO_FILE_MANAGER_H
