// AAC-LC encoder through the Fraunhofer FDK AAC library.
//
// FDK is the same encoder family Alternative A2DP uses, which gives us its
// AAC parameter set (CBR/VBR bitrate modes, peak bitrate, bandwidth,
// afterburner) and lets us change the target bitrate while streaming.
// Raw AAC access units are wrapped in LATM here, as A2DP requires.
#include "svc.h"

#include <algorithm>
#include <cstring>

extern "C" {
#include "avdtp_media.h"
#include "aacenc_lib.h"
}

namespace {

class AacEncoder : public AudioEncoder {
public:
    ~AacEncoder() override
    {
        if (handle_)
            aacEncClose(&handle_);
    }

    bool Init(const LinkInfo &link, const DeviceSettings &settings, std::string &err) override
    {
        linkRate_ = link.sampleRate;
        linkChannels_ = (uint8_t)link.channels;
        linkMaxBitrate_ = link.aac.bitrate ? link.aac.bitrate : 256000;
        linkVbr_ = link.aac.vbr != 0;
        mtu_ = (size_t)link.mtu;
        avdtp_media_init(&media_, 0);

        if (linkRate_ != 44100 && linkRate_ != 48000)
            return err = "FDK AAC: unsupported sample rate " + std::to_string(linkRate_), false;
        if (linkChannels_ != 1 && linkChannels_ != 2)
            return err = "FDK AAC: unsupported channel count", false;

        if (aacEncOpen(&handle_, 0, (UINT)linkChannels_) != AACENC_OK)
            return err = "aacEncOpen failed", false;

        if (aacEncoder_SetParam(handle_, AACENC_AOT, AOT_AAC_LC) != AACENC_OK)
            return err = "FDK AAC: cannot set AAC-LC", false;
        if (aacEncoder_SetParam(handle_, AACENC_SAMPLERATE, linkRate_) != AACENC_OK)
            return err = "FDK AAC: cannot set sample rate", false;
        if (aacEncoder_SetParam(handle_, AACENC_CHANNELMODE,
                                linkChannels_ == 1 ? MODE_1 : MODE_2) != AACENC_OK)
            return err = "FDK AAC: cannot set channel mode", false;
        // Input frames are interleaved L,R; 1 = WAV/MPEG-1 channel order.
        if (aacEncoder_SetParam(handle_, AACENC_CHANNELORDER, 1) != AACENC_OK)
            return err = "FDK AAC: cannot set channel order", false;
        if (aacEncoder_SetParam(handle_, AACENC_TRANSMUX, TT_MP4_RAW) != AACENC_OK)
            return err = "FDK AAC: cannot set raw transport", false;

        if (!ApplySettings(settings, err))
            return false;

        if (aacEncEncode(handle_, nullptr, nullptr, nullptr, nullptr) != AACENC_OK)
            return err = "FDK AAC: encoder init failed", false;

        AACENC_InfoStruct info{};
        if (aacEncInfo(handle_, &info) != AACENC_OK)
            return err = "FDK AAC: aacEncInfo failed", false;
        frameLength_ = info.frameLength ? info.frameLength : 1024;
        outBufSize_ = info.maxOutBufBytes ? info.maxOutBufBytes : 8192;
        outBuf_.resize(outBufSize_);
        latmBuf_.resize(outBufSize_ + 64);
        pcm_.reserve((size_t)frameLength_ * linkChannels_ * 2);
        samplesPerCall_ = frameLength_;
        return true;
    }

    void Encode(const float *frames, size_t count, std::vector<std::vector<uint8_t>> &packets) override
    {
        for (size_t i = 0; i < count * linkChannels_; i++)
            pcm_.push_back((int16_t)std::clamp(frames[i] * 32768.0f, -32768.0f, 32767.0f));

        size_t need = (size_t)frameLength_ * linkChannels_;
        while (pcm_.size() >= need) {
            AACENC_BufDesc in_buf{};
            AACENC_BufDesc out_buf{};
            AACENC_InArgs in_args{};
            AACENC_OutArgs out_args{};
            void *in_ptr = pcm_.data();
            void *out_ptr = outBuf_.data();
            INT in_id = IN_AUDIO_DATA;
            INT out_id = OUT_BITSTREAM_DATA;
            INT in_size = (INT)(need * sizeof(int16_t));
            INT out_size = (INT)outBuf_.size();
            INT in_elem_size = (INT)sizeof(int16_t);
            INT out_elem_size = 1;

            in_buf.numBufs = 1;
            in_buf.bufs = &in_ptr;
            in_buf.bufferIdentifiers = &in_id;
            in_buf.bufSizes = &in_size;
            in_buf.bufElSizes = &in_elem_size;

            out_buf.numBufs = 1;
            out_buf.bufs = &out_ptr;
            out_buf.bufferIdentifiers = &out_id;
            out_buf.bufSizes = &out_size;
            out_buf.bufElSizes = &out_elem_size;

            in_args.numInSamples = (INT)need;
            AACENC_ERROR r = aacEncEncode(handle_, &in_buf, &out_buf, &in_args, &out_args);
            if (r != AACENC_OK)
                break;

            // A full frame is normally consumed; if the encoder asks for less,
            // keep the rest rather than dropping samples.
            size_t consumed = (size_t)out_args.numInSamples;
            if (consumed == 0 || consumed > need)
                consumed = need;
            pcm_.erase(pcm_.begin(), pcm_.begin() + consumed);

            if (out_args.numOutBytes > 0) {
                size_t latm_len = avdtp_latm_write(latmBuf_.data(), latmBuf_.size(), outBuf_.data(),
                                                   (size_t)out_args.numOutBytes, linkRate_,
                                                   (uint8_t)linkChannels_);
                if (latm_len) {
                    std::vector<uint8_t> pkt(mtu_);
                    size_t len = avdtp_media_packet_aac(&media_, pkt.data(), mtu_, latmBuf_.data(), latm_len,
                                                        (uint32_t)frameLength_);
                    if (len) {
                        pkt.resize(len);
                        packets.push_back(std::move(pkt));
                    }
                }
            }
        }
    }

    bool UpdateSettings(const DeviceSettings &settings) override
    {
        std::string err;
        if (!ApplySettings(settings, err))
            return false;
        if (handle_) {
            // FDK accepts parameter changes between frames; request the new
            // bitrate/mode and let the next encode call pick it up.
            if (aacEncoder_SetParam(handle_, AACENC_BITRATE, bitrate_) != AACENC_OK)
                return false;
            if (aacEncoder_SetParam(handle_, AACENC_BITRATEMODE, mode_) != AACENC_OK)
                return false;
        }
        return true;
    }

    void ResetQuality() override {}
    std::string Describe() const override
    {
        return "AAC-LC " + std::to_string(linkRate_) + " Hz, " + std::to_string(linkChannels_) + " ch, " +
               std::to_string(bitrate_ / 1000) + " kbps " + ModeName(mode_);
    }
    std::string Quality() const override
    {
        return std::string(ModeName(mode_)) + " " + std::to_string(bitrate_ / 1000) + "k";
    }
    int NominalKbps() const override { return (int)(bitrate_ / 1000); }
    int BitDepth() const override { return 16; }

private:
    static const char *ModeName(uint8_t m)
    {
        static const char *const names[] = { "CBR", "VBR1", "VBR2", "VBR3", "VBR4", "VBR5" };
        return m < sizeof(names) / sizeof(names[0]) ? names[m] : "?";
    }

    bool ApplySettings(const DeviceSettings &s, std::string &err)
    {
        uint32_t want = s.aacBitrate ? s.aacBitrate : linkMaxBitrate_;
        if (want > linkMaxBitrate_)
            want = linkMaxBitrate_;
        bitrate_ = want ? want : 256000;
        // A headset that did not advertise VBR must get CBR.
        mode_ = linkVbr_ ? s.aacBitrateMode : 0;
        if (mode_ > 5)
            mode_ = 0;
        afterburner_ = s.aacAfterburner;
        peakBitrate_ = s.aacPeakBitrate;
        bandwidth_ = s.aacBandwidth;

        if (!handle_)
            return true;
        if (aacEncoder_SetParam(handle_, AACENC_BITRATE, bitrate_) != AACENC_OK)
            return err = "FDK AAC: cannot set bit rate", false;
        if (aacEncoder_SetParam(handle_, AACENC_BITRATEMODE, mode_) != AACENC_OK)
            return err = "FDK AAC: cannot set bit-rate mode", false;
        if (aacEncoder_SetParam(handle_, AACENC_AFTERBURNER, afterburner_ ? 1 : 0) != AACENC_OK)
            return err = "FDK AAC: cannot set afterburner", false;
        // 0 means "encoder default". Do not pass it to FDK: with VBR mode,
        // an explicit peak bitrate/bandwidth of 0 makes the encoder init fail.
        if (peakBitrate_ && aacEncoder_SetParam(handle_, AACENC_PEAK_BITRATE, peakBitrate_) != AACENC_OK)
            return err = "FDK AAC: cannot set peak bitrate", false;
        if (bandwidth_ && aacEncoder_SetParam(handle_, AACENC_BANDWIDTH, bandwidth_) != AACENC_OK)
            return err = "FDK AAC: cannot set bandwidth", false;
        return true;
    }

    HANDLE_AACENCODER handle_ = nullptr;
    avdtp_media_stream media_{};
    std::vector<int16_t> pcm_;
    std::vector<uint8_t> outBuf_;
    std::vector<uint8_t> latmBuf_;
    uint32_t linkRate_ = 48000;
    uint8_t linkChannels_ = 2;
    uint32_t linkMaxBitrate_ = 256000;
    uint8_t linkVbr_ = 0;
    size_t mtu_ = 679;
    uint32_t bitrate_ = 256000;
    uint8_t mode_ = 0;
    bool afterburner_ = true;
    uint32_t peakBitrate_ = 0;
    uint32_t bandwidth_ = 0;
    UINT frameLength_ = 1024;
    UINT outBufSize_ = 8192;
    size_t samplesPerCall_ = 1024;
};

}  // namespace

std::unique_ptr<AudioEncoder> MakeAacEncoder()
{
    return std::make_unique<AacEncoder>();
}
