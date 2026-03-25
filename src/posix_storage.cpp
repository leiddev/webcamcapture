/**
 * @file posix_storage.cpp
 * @brief POSIX-compliant storage device implementation
 *
 * Implements IStorageDevice using POSIX file APIs for Unix/Linux systems.
 * Provides portable file I/O across POSIX-compatible platforms.
 *
 * Features:
 * - open()/close() system calls for file operations
 * - read()/write() for synchronous I/O
 * - lseek() for random access
 * - ftruncate() for size modification
 *
 * File permissions:
 * - Default: 0644 (owner: rw, group/others: r)
 *
 * Supported access modes:
 * - Write-only: O_WRONLY | O_CREAT | O_TRUNC
 * - Read-only: O_RDONLY
 * - Read-write: O_RDWR | O_CREAT
 */
#ifdef __linux__

#include "storage_device.h"

#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include <cstring>

class PosixStorageDevice : public IStorageDevice {
public:
    ~PosixStorageDevice() override { close(); }

    bool open(const char* path, bool forWrite, bool forRead = false) override {
        if (isOpen_.load(std::memory_order_acquire)) {
            return false;
        }

        int flags = 0;
        if (forWrite && forRead) {
            flags = O_RDWR | O_CREAT;
        } else if (forWrite) {
            flags = O_WRONLY | O_CREAT | O_TRUNC;
        } else if (forRead) {
            flags = O_RDONLY;
        }

        fd_ = ::open(path, flags, 0644);
        if (fd_ < 0) {
            return false;
        }

        isOpen_.store(true, std::memory_order_release);
        return true;
    }

    bool close() override {
        if (!isOpen_.load(std::memory_order_acquire)) {
            return true;
        }

        bool ok = true;
        if (fd_ >= 0) {
            if (::close(fd_) != 0) {
                ok = false;
            }
            fd_ = -1;
        }

        isOpen_.store(false, std::memory_order_release);
        return ok;
    }

    int64_t read(void* buf, int64_t size) override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return -1;
        }
        return ::read(fd_, buf, size);
    }

    int64_t write(const void* buf, int64_t size) override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return -1;
        }
        return ::write(fd_, buf, size);
    }

    int64_t seek(int64_t offset, int whence) override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return -1;
        }
        return ::lseek(fd_, offset, whence);
    }

    int64_t tell() const override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return -1;
        }
        return ::lseek(fd_, 0, SEEK_CUR);
    }

    bool flush() override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return false;
        }
        return (::fsync(fd_) == 0);
    }

    int64_t size() const override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return -1;
        }
        int64_t cur = ::lseek(fd_, 0, SEEK_CUR);
        if (cur < 0) return -1;
        int64_t sz = ::lseek(fd_, 0, SEEK_END);
        if (sz < 0) return -1;
        ::lseek(fd_, cur, SEEK_SET);
        return sz;
    }

    bool truncate(int64_t size) override {
        if (!isOpen_.load(std::memory_order_acquire) || fd_ < 0) {
            return false;
        }
        return (::ftruncate(fd_, size) == 0);
    }

private:
    int fd_ = -1;
};

std::unique_ptr<IStorageDevice> IStorageDevice::create(const char* path) {
    return std::make_unique<PosixStorageDevice>();
}

#endif  // __linux__
