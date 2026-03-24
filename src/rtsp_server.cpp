#include "rtsp_server.h"

#include <iostream>
#include <sstream>
#include <iomanip>

// live555 H.264 discrete framer (for individually delivered NAL units)
#include "H264VideoStreamDiscreteFramer.hh"

H264FramedSource::H264FramedSource(UsageEnvironment& env,
                                   FrameQueue<H264Encoder::EncodedFrame>* frameQueue)
    : FramedSource(env), frameQueue_(frameQueue), dropCount_(0), deliveredCount_(0) {
}

H264FramedSource::~H264FramedSource() {
    // Cancel any pending delayed task callbacks into this object:
    if (nextTask() != nullptr) {
        envir().taskScheduler().unscheduleDelayedTask(nextTask());
        nextTask() = nullptr;
    }
}

H264FramedSource* H264FramedSource::createNew(UsageEnvironment& env,
                                               FrameQueue<H264Encoder::EncodedFrame>* frameQueue) {
    return new H264FramedSource(env, frameQueue);
}

void H264FramedSource::doGetNextFrame() {
    deliverFrame();
}

void H264FramedSource::doStopGettingFrames() {
    if (nextTask() != nullptr) {
        envir().taskScheduler().unscheduleDelayedTask(nextTask());
        nextTask() = nullptr;
    }
}

void H264FramedSource::deliverFrame0(void* clientData) {
    static_cast<H264FramedSource*>(clientData)->deliverFrame();
}

void H264FramedSource::deliverFrame() {
    // If a downstream object hasn't asked for data, there's nothing to do yet.
    if (!isCurrentlyAwaitingData()) {
        return;
    }

    if (!frameQueue_) {
        handleClosure();
        return;
    }

    // Never block the live555 event loop thread. If no frame is available yet,
    // reschedule a short delayed retry.
    if (!frameQueue_->tryPop(currentFrame_)) {
        // Retry shortly (10ms).
        nextTask() = envir().taskScheduler().scheduleDelayedTask(10 * 1000, deliverFrame0, this);
        return;
    }

    // Only flush backlog when the queue has built up significantly (> 20 frames).
    // A small backlog (a few frames) is normal for burst traffic such as IDR frames
    // and should NOT be discarded - doing so causes visible frame drops.
    while (frameQueue_->size() > 20) {
        H264Encoder::EncodedFrame stale;
        if (!frameQueue_->tryPop(stale)) {
            break;
        }
        dropCount_++;
    }

    unsigned frameSize = static_cast<unsigned>(currentFrame_.size);
    // Check for 4-byte big-endian length prefix (used by some encoders)
    const unsigned lenField = (currentFrame_.data[0] << 24) | (currentFrame_.data[1] << 16) |
      (currentFrame_.data[2] << 8) | currentFrame_.data[3]; 
    unsigned data_offset = 0;
    if (frameSize - 4 == lenField) { // first 4 bytes are length prefix (big-endian), followed by NAL data.
        // skip length prefix, live555 not need this
        frameSize -= 4;
        data_offset = 4;
    } else if ((0x00000001 == lenField)) { // first 4 bytes are start code 0x00 0x00 0x00 0x01 prefix
        // skip start code prefix, live555 not need this
        frameSize -= 4;
        data_offset = 4;
    } else if (0x00000100 == (lenField & 0xffffff00)) { // first 3 bytes are start code 0x00 0x00 0x01 prefix
        // skip start code prefix, live555 not need this
        frameSize -= 3;
        data_offset = 3;
    }

    if (frameSize > fMaxSize) {
        fFrameSize = fMaxSize;
        fNumTruncatedBytes = frameSize - fMaxSize;
    } else {
        fFrameSize = frameSize;
        fNumTruncatedBytes = 0;
    }

    if (fFrameSize > 0) {
        memcpy(fTo, currentFrame_.data + data_offset, fFrameSize);
    }

    gettimeofday(&fPresentationTime, nullptr);
    fDurationInMicroseconds = 33333; // ~30fps
    currentFrame_.size = 0;

    deliveredCount_++;
    FramedSource::afterGetting(this);
}

H264OnDemandServerMediaSubsession::H264OnDemandServerMediaSubsession(
    UsageEnvironment& env, StreamReplicator* replicator, int width, int height, unsigned estBitrate)
    : OnDemandServerMediaSubsession(env, True),
      replicator_(replicator), width_(width), height_(height), estBitrate_(estBitrate) {
}

H264OnDemandServerMediaSubsession::~H264OnDemandServerMediaSubsession() {
}

H264OnDemandServerMediaSubsession* H264OnDemandServerMediaSubsession::createNew(
    UsageEnvironment& env, StreamReplicator* replicator, int width, int height, unsigned estBitrate) {
    return new H264OnDemandServerMediaSubsession(env, replicator, width, height, estBitrate);
}

FramedSource* H264OnDemandServerMediaSubsession::createNewStreamSource(
    unsigned clientSessionId, unsigned& estBitrate) {
    estBitrate = estBitrate_;

    if (!replicator_) {
        return nullptr;
    }

    FramedSource* replica = replicator_->createStreamReplica();

    // Use H264VideoStreamDiscreteFramer to receive individual NAL units (bare payload, no start codes).
    // Each deliverFrame() call delivers exactly one NAL unit, matching the encoder's push.
    return H264VideoStreamDiscreteFramer::createNew(envir(), replica, False);
}

RTPSink* H264OnDemandServerMediaSubsession::createNewRTPSink(
    Groupsock* rtpGroupsock, unsigned char rtpPayloadTypeIfDynamic,
    FramedSource* inputSource) {
    return H264VideoRTPSink::createNew(envir(), rtpGroupsock, rtpPayloadTypeIfDynamic);
}

RtspServer::RtspServer()
    : env_(nullptr), rtspServer_(nullptr), session_(nullptr),
      videoSource_(nullptr), subsession_(nullptr), rtpSink_(nullptr),
      frameQueue_(nullptr), rtspPort_(8554), running_(false), scheduler_(nullptr),
      eventLoopRunning_(false), eventLoopWatchVariable_(0), cleanupDone_(false),
      width_(640), height_(480), estBitrate_(2000000) {
    replicator_ = nullptr;
}

RtspServer::~RtspServer() {
    stop();
}

bool RtspServer::init(int port, const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps, int width, int height, unsigned estBitrate) {
    rtspPort_ = port;
    sps_ = sps;
    pps_ = pps;
    estBitrate_ = estBitrate;
    width_ = width;
    height_ = height;

    scheduler_ = BasicTaskScheduler::createNew();
    env_ = BasicUsageEnvironment::createNew(*scheduler_);

    rtspServer_ = RTSPServer::createNew(*env_, port, nullptr);
    if (!rtspServer_) {
        std::cerr << "Failed to create RTSP server on port " << port << std::endl;
        return false;
    }

    // Auto calculate buffer size: buffer 4 seconds of video data
    unsigned int bufferSize = static_cast<unsigned int>(estBitrate * 4 / 8);
    OutPacketBuffer::maxSize = bufferSize;

    return true;
}

void RtspServer::setVideoSource(FrameQueue<H264Encoder::EncodedFrame>* queue) {
    frameQueue_ = queue;
}

void RtspServer::start() {
    if (running_ || !env_ || !rtspServer_) {
        return;
    }

    if (!frameQueue_) {
        std::cerr << "Video source not set" << std::endl;
        return;
    }

    // Auto calculate buffer size: buffer 4 seconds of video data
    unsigned int bufferSize = static_cast<unsigned int>(estBitrate_ * 4 / 8);
    OutPacketBuffer::maxSize = bufferSize;

    videoSource_ = H264FramedSource::createNew(*env_, frameQueue_);

    // Replicate the input stream so multiple RTSP clients don't contend on one FramedSource.
    replicator_ = StreamReplicator::createNew(*env_, videoSource_, False);

    subsession_ = H264OnDemandServerMediaSubsession::createNew(*env_, replicator_, width_, height_, estBitrate_);

    session_ = ServerMediaSession::createNew(*env_, "live", "Camera Stream",
                                              "Live H264 Video Stream", True);
    session_->addSubsession(subsession_);
    rtspServer_->addServerMediaSession(session_);

    char* url = rtspServer_->rtspURL(session_);
    std::cout << "Play video using: " << url << std::endl;
    delete[] url;

    eventLoopWatchVariable_ = 0;
    running_ = true;
}

void RtspServer::stop() {
    bool expected = true;
    if (!running_.compare_exchange_strong(expected, false)) {
        return; // Already stopped
    }
    eventLoopWatchVariable_ = 1; // causes doEventLoop(&watchVar) to return

    // Use mutex to safely determine who should cleanup
    std::lock_guard<std::mutex> lock(stopMutex_);
    if (!eventLoopRunning_.load() && !cleanupDone_.load()) {
        // Event loop already exited, we need to cleanup
        cleanup();
    }
    // Otherwise, cleanup will be called by run() thread after it exits
}

void RtspServer::run() {
    if (!running_) {
        return;
    }

    if (!env_) {
        return;
    }

    eventLoopRunning_.store(true);
    eventLoopWatchVariable_ = 0;
    env_->taskScheduler().doEventLoop(&eventLoopWatchVariable_);
    eventLoopRunning_.store(false);

    // If we've been asked to stop, perform cleanup on the event-loop thread.
    if (!running_) {
        std::lock_guard<std::mutex> lock(stopMutex_);
        if (!cleanupDone_.load()) {
            cleanup();
        }
    }
}

void RtspServer::cleanup() {
    // Prevent double cleanup
    if (cleanupDone_.load()) {
        return;
    }
    cleanupDone_.store(true);

    if (session_ && rtspServer_) {
        //rtspServer_->removeServerMediaSession(session_);
        //Medium::close(session_);
        //session_ = nullptr;
    }

    if (subsession_) {
        //Medium::close(subsession_);
        //subsession_ = nullptr;
    }

    if (replicator_) {
        // Closing the ServerMediaSession/MediaSubsession above should have torn down any active replicas.
        // Be defensive: only close if no replicas remain.
        if (replicator_->numReplicas() == 0) {
            Medium::close(replicator_);
        } else {
            // If replicas remain, we avoid closing to prevent invalidating them mid-shutdown.
            // The RTSP server teardown above should normally prevent this case.
        }
        replicator_ = nullptr;
    }

    if (videoSource_) {
        //Medium::close(videoSource_);
        //videoSource_ = nullptr;
    }

    if (rtpSink_) {
        Medium::close(rtpSink_);
        rtpSink_ = nullptr;
    }

    if (rtspServer_) {
        Medium::close(rtspServer_);
        rtspServer_ = nullptr;
    }

    if (env_) {
        env_->reclaim();
        env_ = nullptr;
    }

    if (scheduler_) {
        delete scheduler_;
        scheduler_ = nullptr;
    }
}
