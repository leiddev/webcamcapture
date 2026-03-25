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

private:
    bool flushInternalNoLock();

    std::unique_ptr<IStorageDevice> underlying_;
    size_t batchSize_;

    std::vector<uint8_t> buffer_;
    size_t buffered_ = 0;  // bytes currently held in buffer
    mutable std::mutex mutex_;
};

#endif  // BUFFERED_STORAGE_H
