/**
 * @file storage_device.h
 * @brief Abstract storage device interface
 *
 * Defines the IStorageDevice interface that provides a unified API for
 * file I/O operations across different platforms. This abstraction allows
 * upper layers to work with storage without knowing platform-specific details.
 *
 * The interface provides:
 * - Basic file operations: open, close, isOpen
 * - Synchronous I/O: read, write, seek, tell
 * - Buffer management: flush, truncate
 * - File size queries
 *
 * Platform implementations:
 * - Win32StorageDevice: Windows platform using Win32 API
 * - PosixStorageDevice: Unix/Linux platform using POSIX calls
 *
 * Usage pattern:
 *     auto device = IStorageDevice::create("path/to/file");
 *     device->open("file.bin", true);  // write mode
 *     device->write(data, size);
 *     device->close();
 */
#ifndef STORAGE_DEVICE_H
#define STORAGE_DEVICE_H

#include <cstdint>
#include <atomic>
#include <memory>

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

#endif  // STORAGE_DEVICE_H
