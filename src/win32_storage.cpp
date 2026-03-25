/**
 * @file win32_storage.cpp
 * @brief Windows platform storage device implementation
 *
 * Implements IStorageDevice using Win32 API for file operations on Windows.
 * This provides low-level file I/O with Windows-specific optimizations.
 *
 * Features:
 * - CreateFile API for file open/close operations
 * - Synchronous read/write with configurable access modes
 * - FILE_SHARE_READ | FILE_SHARE_WRITE for sharing access
 * - Native Windows file handles (HANDLE)
 *
 * Supported access modes:
 * - Write-only: CREATE_ALWAYS, GENERIC_WRITE
 * - Read-only: OPEN_EXISTING, GENERIC_READ
 * - Read-write: CREATE_ALWAYS, GENERIC_READ | GENERIC_WRITE
 */
#ifdef _WIN32

#include "storage_device.h"

#include <windows.h>
#include <cstring>

class Win32StorageDevice : public IStorageDevice {
public:
    ~Win32StorageDevice() override { close(); }

    bool open(const char* path, bool forWrite, bool forRead = false) override {
        if (isOpen_.load(std::memory_order_acquire)) {
            return false;
        }

        DWORD access = 0;
        DWORD creation = 0;

        if (forWrite && forRead) {
            access = GENERIC_READ | GENERIC_WRITE;
            creation = CREATE_ALWAYS;
        } else if (forWrite) {
            access = GENERIC_WRITE;
            creation = CREATE_ALWAYS;
        } else if (forRead) {
            access = GENERIC_READ;
            creation = OPEN_EXISTING;
        }

        hFile_ = CreateFileA(
            path,
            access,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            creation,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );

        if (hFile_ == INVALID_HANDLE_VALUE) {
            hFile_ = nullptr;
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
        if (hFile_ != nullptr) {
            if (!CloseHandle(hFile_)) {
                ok = false;
            }
            hFile_ = nullptr;
        }

        isOpen_.store(false, std::memory_order_release);
        return ok;
    }

    int64_t read(void* buf, int64_t size) override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return -1;
        }

        DWORD bytesRead = 0;
        if (!ReadFile(hFile_, buf, static_cast<DWORD>(size), &bytesRead, nullptr)) {
            return -1;
        }
        return static_cast<int64_t>(bytesRead);
    }

    int64_t write(const void* buf, int64_t size) override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return -1;
        }

        DWORD bytesWritten = 0;
        if (!WriteFile(hFile_, buf, static_cast<DWORD>(size), &bytesWritten, nullptr)) {
            return -1;
        }
        return static_cast<int64_t>(bytesWritten);
    }

    int64_t seek(int64_t offset, int whence) override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return -1;
        }

        DWORD method;
        switch (whence) {
            case SEEK_SET:  method = FILE_BEGIN;   break;
            case SEEK_CUR:  method = FILE_CURRENT; break;
            case SEEK_END:  method = FILE_END;     break;
            default:        return -1;
        }

        LARGE_INTEGER li;
        li.QuadPart = offset;
        li.LowPart = SetFilePointer(hFile_, li.LowPart, &li.HighPart, method);
        if (li.LowPart == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
            return -1;
        }
        return li.QuadPart;
    }

    int64_t tell() const override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return -1;
        }

        LARGE_INTEGER zero = {0};
        LARGE_INTEGER pos;
        if (!SetFilePointerEx(hFile_, zero, &pos, FILE_CURRENT)) {
            return -1;
        }
        return pos.QuadPart;
    }

    bool flush() override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return false;
        }
        return (FlushFileBuffers(hFile_) != 0);
    }

    int64_t size() const override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return -1;
        }

        LARGE_INTEGER fileSize;
        if (!GetFileSizeEx(hFile_, &fileSize)) {
            return -1;
        }
        return fileSize.QuadPart;
    }

    bool truncate(int64_t size) override {
        if (!isOpen_.load(std::memory_order_acquire) || hFile_ == nullptr) {
            return false;
        }

        if (seek(size, SEEK_SET) < 0) {
            return false;
        }
        return (SetEndOfFile(hFile_) != 0);
    }

private:
    HANDLE hFile_ = nullptr;
};

std::unique_ptr<IStorageDevice> IStorageDevice::create(const char* path) {
    return std::make_unique<Win32StorageDevice>();
}

#endif  // _WIN32
