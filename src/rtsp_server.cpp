#include "rtsp_server.h"

#include <iostream>
#include <sstream>
#include <iomanip>

// live555 H.264 discrete framer (for individually delivered NAL units)
#include "H264VideoStreamDiscreteFramer.hh"
// live555 ADTS audio discrete framer
#include "ADTSAudioStreamDiscreteFramer.hh"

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

void H264OnDemandServerMediaSubsession::setSPS_PPS(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    sps_ = sps;
    pps_ = pps;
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

char const* H264OnDemandServerMediaSubsession::getAuxSDPLine(RTPSink* rtpSink, FramedSource* /*inputSource*/) {
    if (sps_.empty() || pps_.empty()) {
        return OnDemandServerMediaSubsession::getAuxSDPLine(rtpSink, nullptr);
    }

    // rockchip stores SPS/PPS with Annex-B start code (4 bytes); strip it for Base64
    const uint8_t* spsData = sps_.data();
    size_t spsLen = sps_.size();
    if (spsLen >= 4 && sps_[0] == 0 && sps_[1] == 0 && (sps_[2] == 1 || (sps_[2] == 0 && sps_[3] == 1))) {
        spsData += 4;
        spsLen -= 4;
    }
    const uint8_t* ppsData = pps_.data();
    size_t ppsLen = pps_.size();
    if (ppsLen >= 4 && pps_[0] == 0 && pps_[1] == 0 && (pps_[2] == 1 || (pps_[2] == 0 && pps_[3] == 1))) {
        ppsData += 4;
        ppsLen -= 4;
    }

    const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char* b64buf = new char[1024];
    char* cur = b64buf;

    auto encodeChunk = [&](const uint8_t* d, size_t len) {
        if (len >= 3) {
            *cur++ = b64[(d[0] >> 2) & 0x3F];
            *cur++ = b64[((d[0] << 4) | (d[1] >> 4)) & 0x3F];
            *cur++ = b64[((d[1] << 2) | (d[2] >> 6)) & 0x3F];
            *cur++ = b64[d[2] & 0x3F];
        } else if (len == 2) {
            *cur++ = b64[(d[0] >> 2) & 0x3F];
            *cur++ = b64[((d[0] << 4) | (d[1] >> 4)) & 0x3F];
            *cur++ = b64[(d[1] << 2) & 0x3F];
            *cur++ = '=';
        } else if (len == 1) {
            *cur++ = b64[(d[0] >> 2) & 0x3F];
            *cur++ = b64[(d[0] << 4) & 0x3F];
            *cur++ = '='; *cur++ = '=';
        }
    };

    for (size_t i = 0; i + 3 <= spsLen; i += 3) encodeChunk(spsData + i, 3);
    encodeChunk(spsData + (spsLen / 3) * 3, spsLen % 3);
    *cur++ = ',';
    for (size_t i = 0; i + 3 <= ppsLen; i += 3) encodeChunk(ppsData + i, 3);
    encodeChunk(ppsData + (ppsLen / 3) * 3, ppsLen % 3);
    *cur = '\0';

    char profile[8] = "000000";
    if (spsLen >= 3) {
        snprintf(profile, sizeof(profile), "%02X%02X%02X", spsData[0], spsData[1], spsData[2]);
    }

    // Build final SDP line into a separate buffer (b64buf holds base64, sdpbuf holds result)
    char* sdpbuf = new char[1024];
    snprintf(sdpbuf, 1024,
             "a=fmtp:96 packetization-mode=1; profile-level-id=%s; sprop-parameter-sets=%s\r\n",
             profile, b64buf);
    delete[] b64buf;
    auxSDPLine_ = sdpbuf;
    return auxSDPLine_.c_str();
}

// --- AACFramedSource implementation ---

AACFramedSource::AACFramedSource(UsageEnvironment& env, FrameQueue<AACFrame>* frameQueue)
    : FramedSource(env), frameQueue_(frameQueue), dropCount_(0), deliveredCount_(0) {
}

AACFramedSource::~AACFramedSource() {
    if (nextTask() != nullptr) {
        envir().taskScheduler().unscheduleDelayedTask(nextTask());
        nextTask() = nullptr;
    }
}

AACFramedSource* AACFramedSource::createNew(UsageEnvironment& env,
                                            FrameQueue<AACFrame>* frameQueue) {
    return new AACFramedSource(env, frameQueue);
}

void AACFramedSource::doGetNextFrame() {
    deliverFrame();
}

void AACFramedSource::doStopGettingFrames() {
    if (nextTask() != nullptr) {
        envir().taskScheduler().unscheduleDelayedTask(nextTask());
        nextTask() = nullptr;
    }
}

void AACFramedSource::deliverFrame0(void* clientData) {
    static_cast<AACFramedSource*>(clientData)->deliverFrame();
}

void AACFramedSource::deliverFrame() {
    if (!isCurrentlyAwaitingData()) {
        return;
    }

    if (!frameQueue_) {
        handleClosure();
        return;
    }

    // Non-blocking pop; retry shortly if no data
    if (!frameQueue_->tryPop(currentFrame_)) {
        nextTask() = envir().taskScheduler().scheduleDelayedTask(10 * 1000, deliverFrame0, this);
        return;
    }

    // Flush backlog if queue is critically full (> 100 frames)
    while (frameQueue_->size() > 100) {
        AACFrame stale;
        if (!frameQueue_->tryPop(stale)) break;
        dropCount_++;
    }

    unsigned frameSize = static_cast<unsigned>(currentFrame_.size);

    if (frameSize > fMaxSize) {
        fFrameSize = fMaxSize;
        fNumTruncatedBytes = frameSize - fMaxSize;
    } else {
        fFrameSize = frameSize;
        fNumTruncatedBytes = 0;
    }

    if (fFrameSize > 0) {
        memcpy(fTo, currentFrame_.data, fFrameSize);
    }

    // Calculate presentation time: pts is in milliseconds
    gettimeofday(&fPresentationTime, nullptr);
    // Duration per AAC frame: ~1024 samples / sampleRate seconds
    fDurationInMicroseconds = 21333; // ~21.3ms at 48kHz (adjust per actual sample rate if needed)
    currentFrame_.size = 0;

    deliveredCount_++;
    FramedSource::afterGetting(this);
}

// --- AACOnDemandServerMediaSubsession implementation ---

AACOnDemandServerMediaSubsession::AACOnDemandServerMediaSubsession(
    UsageEnvironment& env, StreamReplicator* replicator,
    int sampleRate, int channels, unsigned estBitrate)
    : OnDemandServerMediaSubsession(env, True),
      replicator_(replicator), sampleRate_(sampleRate),
      channels_(channels), estBitrate_(estBitrate) {
}

AACOnDemandServerMediaSubsession::~AACOnDemandServerMediaSubsession() {}

AACOnDemandServerMediaSubsession* AACOnDemandServerMediaSubsession::createNew(
    UsageEnvironment& env, StreamReplicator* replicator,
    int sampleRate, int channels, unsigned estBitrate) {
    return new AACOnDemandServerMediaSubsession(env, replicator, sampleRate, channels, estBitrate);
}

void AACOnDemandServerMediaSubsession::setAudioSpecificConfig(const std::vector<uint8_t>& asc) {
    asc_ = asc;
}

FramedSource* AACOnDemandServerMediaSubsession::createNewStreamSource(
    unsigned clientSessionId, unsigned& estBitrate) {
    estBitrate = estBitrate_;

    if (!replicator_) return nullptr;

    FramedSource* replica = replicator_->createStreamReplica();

    // Use ADTSAudioStreamDiscreteFramer to frame individual AAC access units
    // configStr: 4-character hex string for the 2-byte AudioSpecificConfig
    char ascHex[8];
    if (asc_.size() == 2) {
        snprintf(ascHex, sizeof(ascHex), "%02X%02X", asc_[0], asc_[1]);
    } else {
        snprintf(ascHex, sizeof(ascHex), "1210");  // fallback: 44100Hz mono AAC-LC
    }
    return ADTSAudioStreamDiscreteFramer::createNew(envir(), replica, ascHex);
}

RTPSink* AACOnDemandServerMediaSubsession::createNewRTPSink(
    Groupsock* rtpGroupsock, unsigned char rtpPayloadTypeIfDynamic,
    FramedSource* /*inputSource*/) {
    // Use MPEG4GenericRTPSink for AAC-LC audio (RFC 3640 / RFC 3016)
    // configString: hex representation of AudioSpecificConfig (2 bytes = 4 hex chars)
    char ascHex[8];
    if (asc_.size() == 2) {
        snprintf(ascHex, sizeof(ascHex), "%02X%02X", asc_[0], asc_[1]);
    } else {
        snprintf(ascHex, sizeof(ascHex), "1210");  // fallback
    }
    return MPEG4GenericRTPSink::createNew(
        envir(), rtpGroupsock,
        rtpPayloadTypeIfDynamic,
        static_cast<unsigned int>(estBitrate_),
        "audio",
        "AAC-hbr",
        ascHex,
        static_cast<unsigned int>(channels_));
}

char const* AACOnDemandServerMediaSubsession::getAuxSDPLine(RTPSink* rtpSink, FramedSource* /*inputSource*/) {
    if (asc_.empty()) {
        return OnDemandServerMediaSubsession::getAuxSDPLine(rtpSink, nullptr);
    }

    // Convert ASC bytes to hex string for SDP
    char hexBuf[16];
    char* cur = hexBuf;
    for (size_t i = 0; i < asc_.size(); ++i) {
        snprintf(cur, sizeof(hexBuf) - (cur - hexBuf), "%02X", asc_[i]);
        cur += 2;
    }

    // Build SDP fmtp line for MPEG-4 generic audio
    char* sdpbuf = new char[512];
    snprintf(sdpbuf, 512,
             "a=fmtp:97 streamtype=5; profile-level-id=1; "
             "config=%s; "
             "mode=AAC-hbr; "
             "sizelength=13; "
             "indexlength=3; "
             "indexdeltalength=3\r\n",
             hexBuf);
    auxSDPLine_ = sdpbuf;
    return auxSDPLine_.c_str();
}

// --- RtspServer implementation ---

RtspServer::RtspServer()
    : env_(nullptr), rtspServer_(nullptr), session_(nullptr),
      videoSource_(nullptr), subsession_(nullptr), rtpSink_(nullptr),
      audioSource_(nullptr), audioReplicator_(nullptr), audioSubsession_(nullptr),
      frameQueue_(nullptr), audioQueue_(nullptr),
      rtspPort_(8554), running_(false), scheduler_(nullptr),
      eventLoopRunning_(false), eventLoopWatchVariable_(0), cleanupDone_(false),
      width_(640), height_(480), estBitrate_(2000000),
      audioSampleRate_(0), audioChannels_(0), audioBitrate_(0) {
    replicator_ = nullptr;
}

RtspServer::~RtspServer() {
    stop();
}

bool RtspServer::init(int port, const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                       int width, int height, unsigned estBitrate,
                       const std::vector<uint8_t>& audioAsc,
                       int audioSampleRate, int audioChannels, unsigned audioBitrate) {
    rtspPort_ = port;
    sps_ = sps;
    pps_ = pps;
    estBitrate_ = estBitrate;
    width_ = width;
    height_ = height;

    // Audio configuration
    audioAsc_ = audioAsc;
    audioSampleRate_ = audioSampleRate;
    audioChannels_ = audioChannels;
    audioBitrate_ = audioBitrate;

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

void RtspServer::setAudioSource(FrameQueue<AACFrame>* queue) {
    audioQueue_ = queue;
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
    subsession_->setSPS_PPS(sps_, pps_);

    session_ = ServerMediaSession::createNew(*env_, "live", "Camera Stream",
                                              "Live H264 Video Stream", True);
    session_->addSubsession(subsession_);

    // If audio is configured, set up the audio subsession
    if (audioQueue_ && !audioAsc_.empty() && audioSampleRate_ > 0 && audioChannels_ > 0) {
        audioSource_ = AACFramedSource::createNew(*env_, audioQueue_);

        audioReplicator_ = StreamReplicator::createNew(*env_, audioSource_, False);

        audioSubsession_ = AACOnDemandServerMediaSubsession::createNew(
            *env_, audioReplicator_, audioSampleRate_, audioChannels_, audioBitrate_);
        audioSubsession_->setAudioSpecificConfig(audioAsc_);

        session_->addSubsession(audioSubsession_);
    }

    rtspServer_->addServerMediaSession(session_);

    char* url = rtspServer_->rtspURL(session_);
    std::cout << "Play video using: " << url << std::endl;
    if (audioSubsession_) {
        std::cout << "Audio is enabled: " << audioSampleRate_ << "Hz, "
                  << audioChannels_ << " channel(s)" << std::endl;
    }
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

    if (audioSource_) {
        //Medium::close(audioSource_);
        //audioSource_ = nullptr;
    }

    if (audioSubsession_) {
        //Medium::close(audioSubsession_);
        //audioSubsession_ = nullptr;
    }

    if (audioReplicator_) {
        if (audioReplicator_->numReplicas() == 0) {
            Medium::close(audioReplicator_);
        }
        audioReplicator_ = nullptr;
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
