#ifndef FRAME_QUEUE_H
#define FRAME_QUEUE_H

#include <vector>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <memory>

template<typename T>
class FrameQueue {
public:
    explicit FrameQueue(size_t capacity = 5);
    ~FrameQueue();

    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    bool push(T&& item);
    bool push(const T& item);
    bool pop(T& item);

    bool tryPush(T&& item);
    bool tryPop(T& item);

    bool pop(T& item, int timeoutMs);

    bool isEmpty() const;
    bool isFull() const;
    size_t size() const;
    size_t capacity() const { return capacity_; }

    void clear();

    void setBlocking(bool blocking);
    bool isBlocking() const { return blocking_; }

private:
    std::vector<T> buffer_;
    const size_t capacity_;

    size_t writePos_;
    size_t readPos_;
    size_t count_;

    mutable std::mutex mutex_;
    std::condition_variable cvNotEmpty_;
    std::condition_variable cvNotFull_;

    std::atomic<bool> running_;
    bool blocking_;
};

template<typename T>
FrameQueue<T>::FrameQueue(size_t capacity)
    : buffer_(capacity), capacity_(capacity)
    , writePos_(0), readPos_(0), count_(0)
    , running_(true), blocking_(true) {
}

template<typename T>
FrameQueue<T>::~FrameQueue() {
    running_ = false;
    cvNotEmpty_.notify_all();
    cvNotFull_.notify_all();
}

template<typename T>
bool FrameQueue<T>::push(T&& item) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        cvNotFull_.wait(lock, [this]() {
            return count_ < capacity_ || !running_;
        });
    }

    if (count_ >= capacity_) {
        return false;
    }

    buffer_[writePos_] = std::move(item);
    writePos_ = (writePos_ + 1) % capacity_;
    ++count_;

    cvNotEmpty_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::push(const T& item) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        cvNotFull_.wait(lock, [this]() {
            return count_ < capacity_ || !running_;
        });
    }

    if (count_ >= capacity_) {
        return false;
    }

    buffer_[writePos_] = item;
    writePos_ = (writePos_ + 1) % capacity_;
    ++count_;

    cvNotEmpty_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::pop(T& item) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        cvNotEmpty_.wait(lock, [this]() {
            return count_ > 0 || !running_;
        });
    }

    if (count_ == 0) {
        return false;
    }

    item = std::move(buffer_[readPos_]);
    readPos_ = (readPos_ + 1) % capacity_;
    --count_;

    cvNotFull_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::tryPush(T&& item) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (count_ >= capacity_) {
        return false;
    }

    buffer_[writePos_] = std::move(item);
    writePos_ = (writePos_ + 1) % capacity_;
    ++count_;

    cvNotEmpty_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::tryPop(T& item) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (count_ == 0) {
        return false;
    }

    item = std::move(buffer_[readPos_]);
    readPos_ = (readPos_ + 1) % capacity_;
    --count_;

    cvNotFull_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::pop(T& item, int timeoutMs) {
    std::unique_lock<std::mutex> lock(mutex_);

    if (blocking_) {
        auto timeout = std::chrono::milliseconds(timeoutMs);
        bool signaled = cvNotEmpty_.wait_for(lock, timeout, [this]() {
            return count_ > 0 || !running_;
        });

        if (!signaled) {
            return false;
        }
    }

    if (count_ == 0) {
        return false;
    }

    item = std::move(buffer_[readPos_]);
    readPos_ = (readPos_ + 1) % capacity_;
    --count_;

    cvNotFull_.notify_one();
    return true;
}

template<typename T>
bool FrameQueue<T>::isEmpty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_ == 0;
}

template<typename T>
bool FrameQueue<T>::isFull() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_ >= capacity_;
}

template<typename T>
size_t FrameQueue<T>::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_;
}

template<typename T>
void FrameQueue<T>::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    count_ = 0;
    writePos_ = 0;
    readPos_ = 0;
}

template<typename T>
void FrameQueue<T>::setBlocking(bool blocking) {
    std::lock_guard<std::mutex> lock(mutex_);
    blocking_ = blocking;
    if (!blocking_) {
        cvNotEmpty_.notify_all();
        cvNotFull_.notify_all();
    }
}

#endif // FRAME_QUEUE_H
