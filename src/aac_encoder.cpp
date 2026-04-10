// FDK-AAC encoder implementation
#include "aac_encoder.h"
#include <iostream>
#include <fdk-aac/aacenc_lib.h>

// AAC-LC (Low Complexity) fixed frame size: 1024 samples per frame (AAC standard requirement)
static constexpr int AAC_SAMPLES_PER_FRAME = 1024;

// Input buffer size (for 2 channels max)
static constexpr int AAC_INPUT_BUF_SIZE = AAC_SAMPLES_PER_FRAME * 2;

// Output buffer size
static constexpr int AAC_OUTPUT_BUF_SIZE = AAC_INPUT_BUF_SIZE;

class FDKAACEncoder : public AACEncoder {
public:
    FDKAACEncoder()
        : handle_(nullptr)
        , sampleRate_(44100)
        , channels_(1)
        , bitrate_(128000)
        , frameSize_(AAC_SAMPLES_PER_FRAME)
        , frameCount_(0)
        , initialized_(false) {}

    ~FDKAACEncoder() override { close(); }

    bool init(int sampleRate, int channels, int bitrate) override {
        close();

        sampleRate_ = sampleRate;
        channels_ = channels;
        bitrate_ = bitrate;

        // frameSize for AAC-LC is always 1024 samples per frame
        frameSize_ = AAC_SAMPLES_PER_FRAME;

        // Open the encoder - use 0 for encModules (all modules), maxChannels for channels
        AACENC_ERROR err = aacEncOpen(&handle_, 0, static_cast<UINT>(channels_));
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: aacEncOpen failed, err=" << err << std::endl;
            handle_ = nullptr;
            return false;
        }

        // Set audio object type: MPEG-4 AAC LC (value = 2)
        err = aacEncoder_SetParam(handle_, AACENC_AOT, AOT_AAC_LC);
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: AACENC_AOT failed, err=" << err << std::endl;
            aacEncClose(&handle_);
            handle_ = nullptr;
            return false;
        }

        // Set sample rate
        err = aacEncoder_SetParam(handle_, AACENC_SAMPLERATE, static_cast<UINT>(sampleRate_));
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: AACENC_SAMPLERATE failed, err=" << err << std::endl;
            aacEncClose(&handle_);
            handle_ = nullptr;
            return false;
        }

        // Set bitrate
        err = aacEncoder_SetParam(handle_, AACENC_BITRATE, static_cast<UINT>(bitrate_));
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: AACENC_BITRATE failed, err=" << err << std::endl;
            aacEncClose(&handle_);
            handle_ = nullptr;
            return false;
        }

        // Set channel mode using CHANNEL_MODE enum values
        UINT chMode = (channels_ == 1) ? 1 : 2;  // MODE_1 = 1, MODE_2 = 2
        err = aacEncoder_SetParam(handle_, AACENC_CHANNELMODE, chMode);
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: AACENC_CHANNELMODE failed, err=" << err << std::endl;
        }

        // Set transport type: ADTS header
        err = aacEncoder_SetParam(handle_, AACENC_TRANSMUX, TT_MP4_ADTS);
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: AACENC_TRANSMUX failed, err=" << err << std::endl;
        }

        // Initialize the encoder
        err = aacEncEncode(handle_, nullptr, nullptr, nullptr, nullptr);
        if (err != AACENC_OK) {
            std::cerr << "FDKAAC: aacEncEncode init failed, err=" << err << std::endl;
            aacEncClose(&handle_);
            handle_ = nullptr;
            return false;
        }

        initialized_ = true;
        return true;
    }

    void close() override {
        if (handle_) {
            aacEncClose(&handle_);
            handle_ = nullptr;
        }
        initialized_ = false;
    }

    AACFrame encode(const int16_t* pcmData, int samples) override {
        if (!handle_ || !pcmData || samples <= 0) {
            return AACFrame();
        }

        int samplesToEncode = (samples < AAC_INPUT_BUF_SIZE) ? samples : AAC_INPUT_BUF_SIZE;
        for (int i = 0; i < samplesToEncode; ++i) {
            inBuf_[i] = static_cast<INT_PCM>(pcmData[i]);
        }
        // Zero out unused portion of input buffer for FDK-AAC stability
        if (samplesToEncode < AAC_INPUT_BUF_SIZE) {
            memset(inBuf_ + samplesToEncode, 0, (AAC_INPUT_BUF_SIZE - samplesToEncode) * sizeof(INT_PCM));
        }

        // Build input buffer descriptor (local, stack-allocated)
        INT_PCM* inBufs[] = { inBuf_ };
        INT inBufIds[] = { IN_AUDIO_DATA };
        INT inBufSizes[] = { samplesToEncode * static_cast<INT>(sizeof(INT_PCM)) };
        INT inBufElSizes[] = { static_cast<INT>(sizeof(INT_PCM)) };
        AACENC_BufDesc inBufDesc = {};
        inBufDesc.numBufs = 1;
        inBufDesc.bufs = reinterpret_cast<void**>(inBufs);
        inBufDesc.bufferIdentifiers = inBufIds;
        inBufDesc.bufSizes = inBufSizes;
        inBufDesc.bufElSizes = inBufElSizes;

        // Build output buffer descriptor (local, stack-allocated)
        UCHAR* outBufs[] = { outBuf_ };
        INT outBufIds[] = { OUT_BITSTREAM_DATA };
        INT outBufSizes[] = { static_cast<INT>(sizeof(outBuf_)) };
        INT outBufElSizes[] = { 1 };
        AACENC_BufDesc outBufDesc = {};
        outBufDesc.numBufs = 1;
        outBufDesc.bufs = reinterpret_cast<void**>(outBufs);
        outBufDesc.bufferIdentifiers = outBufIds;
        outBufDesc.bufSizes = outBufSizes;
        outBufDesc.bufElSizes = outBufElSizes;

        AACENC_InArgs inArgs = {};
        inArgs.numInSamples = samplesToEncode;
        AACENC_OutArgs outArgs = {};

        // Encode
        AACENC_ERROR err = aacEncEncode(handle_,
                                       &inBufDesc, &outBufDesc,
                                       &inArgs, &outArgs);

        if (err != AACENC_OK && err != AACENC_ENCODE_EOF) {
            return AACFrame();
        }

        if (outArgs.numOutBytes <= 0) {
            return AACFrame();
        }

        // Calculate PTS in milliseconds
        int64_t pts = (frameCount_ * frameSize_ * 1000LL) / sampleRate_;
        frameCount_++;

        // Copy encoded data
        return AACFrame(outBuf_, static_cast<size_t>(outArgs.numOutBytes), pts);
    }

    std::vector<uint8_t> getAudioSpecificConfig() const override {
        // The ASC for AAC-LC is encoded as:
        // 5 bits = audio object type (2 = AAC-LC)
        // 4 bits = sampling frequency index
        // 4 bits = channel configuration
        // We compute the index from the sample rate.
        std::vector<uint8_t> asc(2);

        int srIndex = 4;  // 44100 Hz = index 4
        if (sampleRate_ == 48000) srIndex = 3;
        else if (sampleRate_ == 44100) srIndex = 4;
        else if (sampleRate_ == 32000) srIndex = 5;
        else if (sampleRate_ == 16000) srIndex = 8;
        else if (sampleRate_ == 8000) srIndex = 11;

        int objType = 2;   // AAC-LC
        int chConfig = channels_;

        asc[0] = static_cast<uint8_t>((objType << 3) | (srIndex >> 1));
        asc[1] = static_cast<uint8_t>((srIndex << 7) | (chConfig << 3));

        return asc;
    }

    int getSampleRate() const override { return sampleRate_; }
    int getChannels() const override { return channels_; }
    int getFrameSize() const override { return frameSize_; }
    bool isOpened() const override { return initialized_; }

private:
    HANDLE_AACENCODER handle_;
    int sampleRate_;
    int channels_;
    int bitrate_;
    int frameSize_;   // samples per encoded frame (always 1024 for AAC-LC)
    int64_t frameCount_;
    bool initialized_;

    // Persistent PCM and output buffers
    INT_PCM inBuf_[AAC_INPUT_BUF_SIZE];
    UCHAR outBuf_[AAC_OUTPUT_BUF_SIZE];
};

// Factory-style creation
std::unique_ptr<AACEncoder> createAACEncoder() {
    return std::make_unique<FDKAACEncoder>();
}
