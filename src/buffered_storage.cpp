/**
 * @file buffered_storage.cpp
 * @brief Buffered storage device implementation
 *
 * Implements a buffered wrapper around IStorageDevice to improve write
 * performance by reducing the number of actual I/O operations.
 *
 * Key concepts:
 * - Write buffering: Accumulates data in an internal buffer before flushing
 * - Batch writes: Groups multiple small writes into larger, more efficient I/O
 * - Automatic flush: Ensures all buffered data is written on close or flush()
 * - Thread-safe: Uses mutex to protect buffer operations
 *
 * Performance benefits:
 * - Reduces system call overhead by batching writes
 * - Minimizes disk seek operations
 * - Default batch size: 512KB (suitable for video recording)
 *
 * Usage example:
 *     auto device = std::make_unique<BufferedStorageDevice>(512 * 1024);
 *     device->open("video.ts", true);
 *     // Multiple small writes are buffered and batched
 *     device->close();  // Flushes remaining buffer automatically
 */

#include "buffered_storage.h"

#include <algorithm>
#include <cstring>

BufferedStorageDevice::BufferedStorageDevice(size_t batchSize)
    : batchSize_(batchSize), buffer_(batchSize) {
}

BufferedStorageDevice::~BufferedStorageDevice() {
    if (isOpen_.load(std::memory_order_acquire)) {
        close();
    }
}

bool BufferedStorageDevice::open(const char* path, bool forWrite, bool forRead) {
    if (isOpen_.load(std::memory_order_acquire)) {
        return false;
    }

    underlying_ = IStorageDevice::create(path);
    if (!underlying_ || !underlying_->open(path, forWrite, forRead)) {
        underlying_.reset();
        return false;
    }

    isOpen_.store(true, std::memory_order_release);
    return true;
}

bool BufferedStorageDevice::close() {
    if (!isOpen_.load(std::memory_order_acquire)) {
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        flushInternalNoLock();
    }

    bool ok = underlying_->close();
    underlying_.reset();
    isOpen_.store(false, std::memory_order_release);
    return ok;
}

int64_t BufferedStorageDevice::read(void* buf, int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    return underlying_->read(buf, size);
}

int64_t BufferedStorageDevice::write(const void* buf, int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    if (size <= 0) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    const uint8_t* src = static_cast<const uint8_t*>(buf);
    int64_t remaining = size;

    while (remaining > 0) {
        // Flush buffer if it is full
        if (buffered_ == buffer_.size()) {
            if (!flushInternalNoLock()) {
                return (size - remaining) > 0 ? (size - remaining) : -1;
            }
        }

        size_t spaceInBuf = buffer_.size() - buffered_;
        size_t toCopy = static_cast<size_t>(std::min<int64_t>(remaining, static_cast<int64_t>(spaceInBuf)));

        std::memcpy(buffer_.data() + buffered_, src, toCopy);
        src += toCopy;
        buffered_ += toCopy;
        remaining -= toCopy;
    }

    // If buffered amount reaches the batch threshold, flush immediately.
    if (buffered_ >= batchSize_) {
        if (!flushInternalNoLock()) {
            return (size - remaining) > 0 ? (size - remaining) : -1;
        }
    }

    return size;
}

int64_t BufferedStorageDevice::seek(int64_t offset, int whence) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (buffered_ > 0) {
        flushInternalNoLock();
    }
    return underlying_->seek(offset, whence);
}

int64_t BufferedStorageDevice::tell() const {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    return underlying_->tell();
}

bool BufferedStorageDevice::flush() {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!flushInternalNoLock()) {
        return false;
    }
    return underlying_->flush();
}

int64_t BufferedStorageDevice::size() const {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    return underlying_->size();
}

bool BufferedStorageDevice::truncate(int64_t size) {
    if (!isOpen_.load(std::memory_order_acquire) || !underlying_) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (buffered_ > 0) {
        flushInternalNoLock();
    }
    return underlying_->truncate(size);
}

bool BufferedStorageDevice::flushInternalNoLock() {
    if (buffered_ == 0) {
        return true;
    }

    int64_t written = underlying_->write(buffer_.data(), static_cast<int64_t>(buffered_));
    buffered_ = 0;

    if (written < 0) {
        return false;
    }
    return true;
}
