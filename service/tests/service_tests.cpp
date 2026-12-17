// Unit tests for the encoder service building blocks (no audio devices, no driver).
#include "../svc.h"

#include <cmath>
#include <cstdio>

extern "C" {
#include "avdtp_media.h"
}

static int g_checks, g_failures;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        g_checks++;                                                                     \
        if (!(cond)) {                                                                  \
            g_failures++;                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                               \
    } while (0)

static const double kPi = 3.14159265358979323846;

static std::vector<float> Sine(double freq, double rate, size_t frames, int channels, double amp = 0.5)
{
    std::vector<float> v(frames * channels);
    for (size_t i = 0; i < frames; i++)
        for (int c = 0; c < channels; c++)
            v[i * channels + c] = (float)(amp * std::sin(2 * kPi * freq * i / rate));
    return v;
}

// SNR of a resampled sine against the ideal sine at the output rate.
static double ResampleSnr(double inRate, double outRate, double freq)
{
    Resampler rs(inRate, outRate, 2);
    std::vector<float> in = Sine(freq, inRate, (size_t)inRate, 2), out;
    // feed in uneven chunks, like the capture loop does
    for (size_t pos = 0; pos < in.size() / 2;) {
        size_t n = std::min<size_t>(37 + pos % 500, in.size() / 2 - pos);
        rs.Process(in.data() + pos * 2, n, out);
        pos += n;
    }
    double sig = 0, noise = 0;
    size_t frames = out.size() / 2;
    for (size_t i = frames / 4; i < frames * 3 / 4; i++) {
        double ideal = 0.5 * std::sin(2 * kPi * freq * i / outRate);
        sig += ideal * ideal;
        noise += (out[2 * i] - ideal) * (out[2 * i] - ideal) + (out[2 * i + 1] - ideal) * (out[2 * i + 1] - ideal) / 1.0;
    }
    noise /= 2;
    return 10 * std::log10(sig / (noise > 0 ? noise : 1e-30));
}

static void TestResampler()
{
    double up = ResampleSnr(48000, 96000, 1000);
    double cd = ResampleSnr(44100, 96000, 3000);
    double down = ResampleSnr(96000, 48000, 1000);
    double same = ResampleSnr(48000, 48000, 1000);
    printf("resampler SNR: 48->96k %.1f dB, 44.1->96k %.1f dB, 96->48k %.1f dB, 48->48k %.1f dB\n", up, cd, down, same);
    CHECK(up > 60);
    CHECK(cd > 60);
    CHECK(down > 60);
    CHECK(same > 100);

    // length: one second in, about one second out
    Resampler rs(44100, 96000, 1);
    std::vector<float> in(44100, 0.0f), out;
    rs.Process(in.data(), in.size(), out);
    CHECK(out.size() > 95900 && out.size() <= 96000);
}

static void TestSettings()
{
    // As written by ui/AacConfig (System.Text.Json, camelCase, string enums).
    const char *json = "\xEF\xBB\xBF{\r\n  \"devices\": {\r\n    \"12:34:56:78:9A:BC\": {\r\n"
                       "      \"driver\": \"Aac\",\r\n      \"codec\": \"AAC\",\r\n      \"allowMono\": true,\r\n"
                       "      \"allowStereo\": true,\r\n      \"rate44\": false,\r\n      \"rate48\": true,\r\n"
                       "      \"rate88\": false,\r\n      \"rate96\": true,\r\n      \"aacPreferredRate\": 44100,\r\n"
                       "      \"bits16\": true,\r\n"
                       "      \"bits24\": true,\r\n      \"aacBitrate\": 192000,\r\n"
                       "      \"aacBitrateMode\": \"VBR\",\r\n      \"aacPeakBitrate\": 256000,\r\n"
                       "      \"aacBandwidth\": 20000,\r\n      \"aacAfterburner\": false,\r\n"
                       "      \"holdSeconds\": 15\r\n    },\r\n"
                       "    \"66:77:88:99:AA:BB\": { \"codec\": \"SBC\", \"quality\": \"MQ\" }\r\n  }\r\n}\r\n";
    DeviceSettings s;
    std::string note;
    CHECK(ParseSettings(json, "12:34:56:78:9A:BC", s, note));
    CHECK(s.aac);
    CHECK(s.aacFreqMask == AAC_FREQ_48000);
    CHECK(s.aacPreferredRate == 44100);
    CHECK(s.aacCmMask == (AAC_CM_STEREO | AAC_CM_MONO));
    CHECK(s.aacBitrate == 192000);
    CHECK(s.aacBitrateMode == 3);
    CHECK(s.aacPeakBitrate == 256000);
    CHECK(s.aacBandwidth == 20000);
    CHECK(!s.aacAfterburner);
    CHECK(s.holdSeconds == 15);
    a2dp_prefs p = ToPrefs(s);
    CHECK(p.aac_pref_rate == 48000);
    CHECK(p.allow_aac == 1);
    CHECK(p.allow_ldac == 0);

    CHECK(ParseSettings(json, "66:77:88:99:AA:BB", s, note));
    CHECK(!s.aac);
    CHECK(!ParseSettings(json, "00:11:22:33:44:55", s, note));      // unknown device: defaults
    CHECK(s.aac && s.aacBitrateMode == 0 && s.aacAfterburner && s.holdSeconds == 3);
    CHECK(!ParseSettings("{ \"devices\": ", "12:34:56:78:9A:BC", s, note));  // truncated file
    CHECK(!ParseSettings("{\"devices\":{\"12:34:56:78:9A:BC\":{\"rate44\":false,\"rate48\":false,"
                         "\"rate88\":false,\"rate96\":false}}}", "12:34:56:78:9A:BC", s, note));  // no rates allowed
    CHECK(s.aacFreqMask == (AAC_FREQ_44100 | AAC_FREQ_48000));

    CHECK(ParseSettings("{\"devices\":{\"12:34:56:78:9A:BC\":{\"rate44\":true,\"rate48\":true,"
                        "\"aacPreferredRate\":44100}}}", "12:34:56:78:9A:BC", s, note));
    CHECK(s.aacPreferredRate == 44100);
    CHECK(ToPrefs(s).aac_pref_rate == 44100);

    CHECK(ParseAddress("12:34:56:78:9A:BC") == 0x123456789ABCull);
    CHECK(ParseAddress("123456789ABC") == 0x123456789ABCull);
    CHECK(ParseAddress("12:34:56") == 0);
    CHECK(FormatAddress(0x123456789ABCull) == "12:34:56:78:9A:BC");
}

static uint32_t Be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void CheckStream(const std::vector<std::vector<uint8_t>> &packets, size_t mtu, uint32_t tsPerFrame,
                        uint8_t sync)
{
    CHECK(!packets.empty());
    uint32_t ts = 0;
    for (size_t i = 0; i < packets.size(); i++) {
        const auto &p = packets[i];
        CHECK(p.size() <= mtu && p.size() > 13);
        CHECK(p[0] == 0x80 && (p[1] & 0x7F) == 96);
        CHECK(((p[2] << 8) | p[3]) == (int)(i & 0xFFFF));
        CHECK(Be32(p.data() + 4) == ts);
        CHECK(Be32(p.data() + 8) == 0);  // SSRC 0, as in the reference
        unsigned frames = p[12] & 0x0F;
        CHECK(frames >= 1);
        CHECK(p[13] == sync);
        ts += frames * tsPerFrame;
    }
}

static void TestAac()
{
    LinkInfo link;
    link.codec = "AAC";
    link.sampleRate = 48000;
    link.channels = 2;
    link.mtu = 895;
    link.aac = { AAC_OBJECT_MPEG4_LC, AAC_FREQ_48000, AAC_CM_STEREO, 0, 256000 };
    DeviceSettings s;
    std::string err;
    auto enc = MakeAacEncoder();
    CHECK(enc->Init(link, s, err));
    std::vector<float> pcm = Sine(1000, 48000, 48000, 2);
    std::vector<std::vector<uint8_t>> packets;
    enc->Encode(pcm.data(), 48000, packets);
    CHECK(packets.size() >= 45 && packets.size() <= 49);
    CHECK(packets[10].size() > 12);
    CHECK(packets[10][0] == 0x80);
    CHECK((packets[10][1] & 0x80) != 0); /* AAC marker bit */
    CHECK(enc->NominalKbps() == 256);
    CHECK(enc->Quality().find("CBR") == 0);

    /* live bit rate change: the same encoder, no stream restart */
    s.aacBitrate = 128000;
    CHECK(enc->UpdateSettings(s));
    CHECK(enc->NominalKbps() == 128);
    packets.clear();
    enc->Encode(pcm.data(), 48000, packets);
    CHECK(!packets.empty());
}

static void TestAacVbr()
{
    LinkInfo link;
    link.codec = "AAC";
    link.sampleRate = 48000;
    link.channels = 2;
    link.mtu = 895;
    link.aac = { AAC_OBJECT_MPEG4_LC, AAC_FREQ_48000, AAC_CM_STEREO, 1, 256000 };
    DeviceSettings s;
    s.aacBitrate = 192000;
    s.aacBitrateMode = 3;
    s.aacPeakBitrate = 256000;
    s.aacBandwidth = 20000;
    s.aacAfterburner = false;
    std::string err;
    auto enc = MakeAacEncoder();
    CHECK(enc->Init(link, s, err));
    CHECK(enc->Quality().find("VBR3") == 0);
    std::vector<float> pcm = Sine(1000, 48000, 4800, 2);
    std::vector<std::vector<uint8_t>> packets;
    enc->Encode(pcm.data(), 4800, packets);
    CHECK(!packets.empty());

    /* VBR with peak/bandwidth left at their defaults (0) must still initialize. */
    DeviceSettings defaults;
    defaults.aacBitrateMode = 3;
    auto encDefaults = MakeAacEncoder();
    CHECK(encDefaults->Init(link, defaults, err));
    std::vector<std::vector<uint8_t>> defaultPackets;
    encDefaults->Encode(pcm.data(), 4800, defaultPackets);
    CHECK(!defaultPackets.empty());

    /* Switching back to CBR and defaults at runtime must succeed. */
    s.aacBitrateMode = 0;
    s.aacPeakBitrate = 0;
    s.aacBandwidth = 0;
    CHECK(enc->UpdateSettings(s));
    CHECK(enc->Quality().find("CBR") == 0);
    packets.clear();
    enc->Encode(pcm.data(), 4800, packets);
    CHECK(!packets.empty());
}

// The service renegotiates a stream set up elsewhere only when it contradicts the settings.
static void TestConfigMatches()
{
    DeviceSettings s;  // AAC, 48 kHz, stereo by default
    LinkInfo link;
    link.codec = "AAC";
    link.sampleRate = 48000;
    link.aac.channels = AAC_CM_STEREO;
    CHECK(ConfigMatches(ToPrefs(s), link));       // what the driver negotiates at device start
    link.aac.channels = AAC_CM_MONO;
    CHECK(!ConfigMatches(ToPrefs(s), link));      // channel mode not allowed
    link.aac.channels = AAC_CM_STEREO;
    s.aacFreqMask = AAC_FREQ_44100;
    CHECK(!ConfigMatches(ToPrefs(s), link));      // 48 kHz no longer allowed
    link.sampleRate = 44100;
    CHECK(ConfigMatches(ToPrefs(s), link));
    s.aac = false;
    CHECK(!ConfigMatches(ToPrefs(s), link));      // SBC chosen, AAC running
    link.codec = "SBC";
    CHECK(ConfigMatches(ToPrefs(s), link));
    s.aac = true;
    CHECK(ConfigMatches(ToPrefs(s), link));       // SBC: the sink may have no AAC, keep it

    DeviceSettings a, b;
    b.aacBitrate = 128000;
    CHECK(SameLinkPrefs(a, b));                   // encoder-only bitrate change keeps the stream
    b.aacBitrateMode = 3;
    CHECK(!SameLinkPrefs(a, b));                  // CBR -> VBR needs a new AAC configuration
    a.aacBitrateMode = 1;
    b.aacBitrateMode = 3;
    CHECK(SameLinkPrefs(a, b));                   // VBR level is encoder-only
    b.aacFreqMask = AAC_FREQ_44100;
    CHECK(!SameLinkPrefs(a, b));

    DeviceSettings c, d;
    c.aacPreferredRate = 44100;
    d.aacPreferredRate = 48000;
    CHECK(!SameLinkPrefs(c, d));                  // preferred sampling frequency is a link setting
    d.aacPreferredRate = 44100;
    CHECK(SameLinkPrefs(c, d));
}

static void TestSbc()
{
    LinkInfo link;
    link.codec = "SBC";
    link.sampleRate = 48000;
    link.channels = 2;
    link.mtu = 679;
    link.sbc = { SBC_FREQ_48000, SBC_CM_JOINT, SBC_BLOCK_16, SBC_SUBBANDS_8, SBC_ALLOC_LOUDNESS, 2, 53 };
    DeviceSettings s;
    std::string err;
    auto enc = MakeSbcEncoder();
    CHECK(enc->Init(link, s, err));
    std::vector<float> pcm = Sine(1000, 48000, 48000, 2);
    std::vector<std::vector<uint8_t>> packets;
    enc->Encode(pcm.data(), 48000, packets);
    CheckStream(packets, 679, 128, 0x9C);
    // joint stereo, bitpool 53: 119-byte frames, 5 per packet within MTU 679
    CHECK(packets[3].size() == 13 + 5 * 119);
    CHECK(enc->NominalKbps() == 357);
    // SBC header: 48 kHz (0b11), 16 blocks (0b11), joint stereo (0b11), loudness, 8 subbands
    CHECK(packets[3][14] == 0xFD);
    CHECK(packets[3][15] == 53);

    link.sbc.max_bitpool = 250;  // a sink allowing more: we still cap at 53
    auto enc2 = MakeSbcEncoder();
    CHECK(enc2->Init(link, s, err));
    CHECK(enc2->Quality() == "bp53");
}

int main()
{
    TestResampler();
    TestSettings();
    TestAac();
    TestAacVbr();
    TestConfigMatches();
    TestSbc();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
