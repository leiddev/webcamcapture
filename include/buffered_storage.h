#ifndef BUFFERED_STORAGE_H
#define BUFFERED_STORAGE_H

#include "storage_device.h"

#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

class BufferedStorageDevice : public IStorageDevice {
public:
    explicit BufferedStorageDevice(size_t batchSize = 512 * 1024);
    ~BufferedStorageDevice() override;

    bool open(const char* path, bool forWrite, bool forRead = false) override;
    bool close() override;

    int64_t read(void* buf, int64_t size) override;
    int64_t write(const void* buf, int64_t size) override;
    int64_t seek(int64_t offset, int whence) override;
    int64_t tell() const override;

    bool flush() override;
    int64_t size() const override;
    bool truncate(int64_t size) override;

    // MOOV phase API - for MP4 finalization optimization
    // Note: read() returns -1 during MOOV phase (not supported)
    void enterMoovPhase();
    void exitMoovPhase();

private:
    bool flushInternalNoLock();

    // Basic batch buffering (Body phase)
    std::unique_ptr<IStorageDevice> underlying_;  // wrapped storage device
    size_t batchSize_;                            // batch buffer size (default 512KB)
    std::vector<uint8_t> buffer_;                 // batch buffer memory
    size_t buffered_ = 0;                         // bytes currently held in buffer
    int64_t underlyingPos_ = 0;                   // tracked position in the underlying file

    // MOOV phase state
    bool moovInProgress_ = false;                 // whether MOOV phase is active
    int64_t moovStartPos_ = 0;                    // file position where MOOV begins
    size_t moovBuffered_ = 0;                     // highest written byte offset + 1 within MOOV
    int64_t moovWritePos_ = 0;                    // virtual write cursor within MOOV (file offset)
    int64_t moovVirtualPos_ = 0;                  // virtual file pointer as seen by mp4v2
    std::vector<uint8_t> moovBuffer_;             // buffer for MOOV atom data

    mutable std::mutex mutex_;                    // thread safety
};

#endif  // BUFFERED_STORAGE_H
