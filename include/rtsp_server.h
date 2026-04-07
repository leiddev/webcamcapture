#ifndef RTSP_SERVER_H
#define RTSP_SERVER_H

#include <string>
#include <memory>
#include <vector>
#include <atomic>
#include <mutex>

#include "BasicUsageEnvironment/BasicUsageEnvironment.hh"
#include "liveMedia/liveMedia.hh"
#include "liveMedia/StreamReplicator.hh"
#include "groupsock/GroupsockHelper.hh"

#include "h264_encoder.h"
#include "frame_queue.h"
#include "aac_encoder.h"

// AACFramedSource: delivers AAC frames from a queue to the RTSP server
class AACFramedSource : public FramedSource {
public:
    static AACFramedSource* createNew(UsageEnvironment& env,
                                       FrameQueue<AACFrame>* frameQueue);

    unsigned dropCount() const { return dropCount_; }
    unsigned deliveredCount() const { return deliveredCount_; }

protected:
    AACFramedSource(UsageEnvironment& env, FrameQueue<AACFrame>* frameQueue);
    virtual ~AACFramedSource();

    virtual void doGetNextFrame() override;
    virtual void doStopGettingFrames() override;

private:
    static void deliverFrame0(void* clientData);
    void deliverFrame();

    FrameQueue<AACFrame>* frameQueue_;
    AACFrame currentFrame_;
    unsigned dropCount_ = 0;
    unsigned deliveredCount_ = 0;
};

// AACOnDemandServerMediaSubsession: RTSP subsession for AAC audio
class AACOnDemandServerMediaSubsession : public OnDemandServerMediaSubsession {
public:
    static AACOnDemandServerMediaSubsession* createNew(
        UsageEnvironment& env, StreamReplicator* replicator,
        int sampleRate, int channels, unsigned estBitrate);

    void setAudioSpecificConfig(const std::vector<uint8_t>& asc);

protected:
    AACOnDemandServerMediaSubsession(UsageEnvironment& env,
                                     StreamReplicator* replicator,
                                     int sampleRate, int channels,
                                     unsigned estBitrate);
    virtual ~AACOnDemandServerMediaSubsession();

    virtual FramedSource* createNewStreamSource(unsigned clientSessionId, unsigned& estBitrate) override;
    virtual RTPSink* createNewRTPSink(Groupsock* rtpGroupsock,
                                      unsigned char rtpPayloadTypeIfDynamic,
                                      FramedSource* inputSource) override;
    virtual char const* getAuxSDPLine(RTPSink* rtpSink, FramedSource* inputSource) override;

private:
    StreamReplicator* replicator_;
    int sampleRate_;
    int channels_;
    unsigned estBitrate_;
    std::vector<uint8_t> asc_;
    std::string auxSDPLine_;
};

class H264FramedSource : public FramedSource {
public:
    static H264FramedSource* createNew(UsageEnvironment& env,
                                       FrameQueue<H264Encoder::EncodedFrame>* frameQueue);

    unsigned dropCount() const { return dropCount_; }
    unsigned deliveredCount() const { return deliveredCount_; }

protected:
    H264FramedSource(UsageEnvironment& env,
                    FrameQueue<H264Encoder::EncodedFrame>* frameQueue);
    virtual ~H264FramedSource();

    virtual void doGetNextFrame();
    virtual void doStopGettingFrames();

private:
    static void deliverFrame0(void* clientData);
    void deliverFrame();

    FrameQueue<H264Encoder::EncodedFrame>* frameQueue_;
    H264Encoder::EncodedFrame currentFrame_;
    unsigned dropCount_;
    unsigned deliveredCount_;
};

class H264OnDemandServerMediaSubsession : public OnDemandServerMediaSubsession {
public:
    static H264OnDemandServerMediaSubsession* createNew(UsageEnvironment& env,
                                                        StreamReplicator* replicator,
                                                        int width, int height,
                                                        unsigned estBitrate);

    void setSPS_PPS(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps);

protected:
    H264OnDemandServerMediaSubsession(UsageEnvironment& env,
                                      StreamReplicator* replicator,
                                      int width, int height,
                                      unsigned estBitrate);
    virtual ~H264OnDemandServerMediaSubsession();

    virtual FramedSource* createNewStreamSource(unsigned clientSessionId, unsigned& estBitrate);
    virtual RTPSink* createNewRTPSink(Groupsock* rtpGroupsock, unsigned char rtpPayloadTypeIfDynamic,
                                       FramedSource* inputSource);
    virtual char const* getAuxSDPLine(RTPSink* rtpSink, FramedSource* inputSource) override;

private:
    StreamReplicator* replicator_;
    int width_;
    int height_;
    unsigned estBitrate_;
    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
    std::string auxSDPLine_;
};

class RtspServer {
public:
    RtspServer();
    ~RtspServer();

    bool init(int port = 8554,
              const std::vector<uint8_t>& sps = {},
              const std::vector<uint8_t>& pps = {},
              int width = 640,
              int height = 480,
              unsigned estBitrate = 2000000,
              const std::vector<uint8_t>& audioAsc = {},
              int audioSampleRate = 0,
              int audioChannels = 0,
              unsigned audioBitrate = 0);

    void setVideoSource(FrameQueue<H264Encoder::EncodedFrame>* queue);
    void setAudioSource(FrameQueue<AACFrame>* queue);
    void start();
    void stop();
    void run();

    bool isRunning() const { return running_; }
    int getPort() const { return rtspPort_; }
    H264FramedSource* getVideoSource() const { return videoSource_; }
    AACFramedSource* getAudioSource() const { return audioSource_; }

private:
    void cleanup();

    BasicUsageEnvironment* env_;
    RTSPServer* rtspServer_;
    ServerMediaSession* session_;
    H264FramedSource* videoSource_;
    StreamReplicator* replicator_;
    H264OnDemandServerMediaSubsession* subsession_;
    H264VideoRTPSink* rtpSink_;

    // Audio members
    AACFramedSource* audioSource_;
    StreamReplicator* audioReplicator_;
    AACOnDemandServerMediaSubsession* audioSubsession_;
    FrameQueue<AACFrame>* audioQueue_;

    FrameQueue<H264Encoder::EncodedFrame>* frameQueue_;

    int rtspPort_;
    std::atomic<bool> running_;
    TaskScheduler* scheduler_;
    std::atomic<bool> eventLoopRunning_;
    EventLoopWatchVariable eventLoopWatchVariable_;
    std::mutex stopMutex_;  // Protects cleanup timing
    std::atomic<bool> cleanupDone_;

    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
    unsigned estBitrate_;
    int width_;
    int height_;

    // Audio configuration
    std::vector<uint8_t> audioAsc_;
    int audioSampleRate_;
    int audioChannels_;
    unsigned audioBitrate_;
};

#endif // RTSP_SERVER_H
