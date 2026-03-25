#ifndef STORAGE_DEVICE_H
#define STORAGE_DEVICE_H

#include <cstdint>
#include <atomic>
#include <memory>

#include "mp4v2/mp4v2.h"

class IStorageDevice {
public:
    virtual ~IStorageDevice() = default;

    virtual bool open(const char* path, bool forWrite, bool forRead = false) = 0;
    virtual bool close() = 0;

    virtual int64_t read(void* buf, int64_t size) = 0;
    virtual int64_t write(const void* buf, int64_t size) = 0;
    virtual int64_t seek(int64_t offset, int whence) = 0;
    virtual int64_t tell() const = 0;

    virtual bool flush() = 0;
    virtual int64_t size() const = 0;
    virtual bool truncate(int64_t size) = 0;

    bool isOpen() const { return isOpen_.load(std::memory_order_acquire); }

    static std::unique_ptr<IStorageDevice> create(const char* path);

protected:
    std::atomic<bool> isOpen_{false};
};

MP4IOCallbacks makeMp4Callbacks(IStorageDevice* dev);

#endif  // STORAGE_DEVICE_H
