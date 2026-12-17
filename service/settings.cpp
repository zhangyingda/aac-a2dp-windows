#include "svc.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

// ---- minimal JSON reader (objects, arrays, strings, numbers, literals) ----

namespace {

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    const Json *Get(const std::string &key) const
    {
        auto it = obj.find(key);
        return type == Object && it != obj.end() ? &it->second : nullptr;
    }
};

class Parser {
public:
    explicit Parser(const std::string &text) : t_(text) {}

    bool Parse(Json &out)
    {
        return Value(out) && (Ws(), i_ == t_.size());
    }

private:
    void Ws()
    {
        while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\r' || t_[i_] == '\n'))
            i_++;
    }

    bool Lit(const char *word)
    {
        size_t n = strlen(word);
        if (t_.compare(i_, n, word) != 0)
            return false;
        i_ += n;
        return true;
    }

    bool Str(std::string &out)
    {
        if (t_[i_] != '"')
            return false;
        for (i_++; i_ < t_.size(); i_++) {
            char c = t_[i_];
            if (c == '"') {
                i_++;
                return true;
            }
            if (c == '\\' && i_ + 1 < t_.size()) {
                char e = t_[++i_];
                if (e == 'u') {  // keep \uXXXX escapes as-is: only ASCII keys/values matter here
                    out += "\\u";
                    continue;
                }
                out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
                continue;
            }
            out += c;
        }
        return false;
    }

    bool Value(Json &v)
    {
        Ws();
        if (i_ >= t_.size())
            return false;
        char c = t_[i_];
        if (c == '{') {
            v.type = Json::Object;
            i_++;
            Ws();
            if (t_[i_] == '}')
                return i_++, true;
            for (;;) {
                std::string key;
                Ws();
                if (!Str(key))
                    return false;
                Ws();
                if (t_[i_++] != ':')
                    return false;
                if (!Value(v.obj[key]))
                    return false;
                Ws();
                if (t_[i_] == ',') {
                    i_++;
                    continue;
                }
                return t_[i_++] == '}';
            }
        }
        if (c == '[') {
            v.type = Json::Array;
            i_++;
            Ws();
            if (t_[i_] == ']')
                return i_++, true;
            for (;;) {
                v.arr.emplace_back();
                if (!Value(v.arr.back()))
                    return false;
                Ws();
                if (t_[i_] == ',') {
                    i_++;
                    continue;
                }
                return t_[i_++] == ']';
            }
        }
        if (c == '"')
            return v.type = Json::String, Str(v.s);
        if (Lit("true"))
            return v.type = Json::Bool, v.b = true, true;
        if (Lit("false"))
            return v.type = Json::Bool, v.b = false, true;
        if (Lit("null"))
            return v.type = Json::Null, true;
        char *end = nullptr;
        v.n = strtod(t_.c_str() + i_, &end);
        if (end == t_.c_str() + i_)
            return false;
        v.type = Json::Number;
        i_ = end - t_.c_str();
        return true;
    }

    const std::string &t_;
    size_t i_ = 0;
};

bool Flag(const Json &dev, const char *key, bool fallback)
{
    const Json *v = dev.Get(key);
    return v && v->type == Json::Bool ? v->b : fallback;
}

std::string Text(const Json &dev, const char *key, const char *fallback)
{
    const Json *v = dev.Get(key);
    return v && v->type == Json::String ? v->s : fallback;
}

}  // namespace

std::string DataRoot()
{
    const char *pd = getenv("ProgramData");
    return std::string(pd ? pd : "C:\\ProgramData") + "\\AacA2dp";
}

bool LoadSettings(const std::string &address, DeviceSettings &out, std::string &note)
{
    out = DeviceSettings();
    std::ifstream f(DataRoot() + "\\settings.json", std::ios::binary);
    if (!f) {
        note = "no settings.json, using defaults";
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    return ParseSettings(ss.str(), address, out, note);
}

bool ParseSettings(std::string text, const std::string &address, DeviceSettings &out, std::string &note)
{
    out = DeviceSettings();
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF)
        text.erase(0, 3);  // UTF-8 BOM

    Json root;
    if (!Parser(text).Parse(root)) {
        note = "settings.json is not valid JSON, using defaults";
        return false;
    }
    const Json *devices = root.Get("devices");
    const Json *dev = devices ? devices->Get(address) : nullptr;
    if (!dev) {
        note = "no settings for " + address + ", using defaults";
        return false;
    }

    std::string codec = Text(*dev, "codec", "AAC");
    out.aac = codec != "SBC";
    out.aacFreqMask = 0;
    if (Flag(*dev, "rate44", true)) out.aacFreqMask |= AAC_FREQ_44100;
    if (Flag(*dev, "rate48", true)) out.aacFreqMask |= AAC_FREQ_48000;
    if (const Json *pr = dev->Get("aacPreferredRate"); pr && pr->type == Json::Number &&
        (pr->n == 0 || pr->n == 44100 || pr->n == 48000))
        out.aacPreferredRate = (uint32_t)pr->n;
    out.aacCmMask = 0;
    if (Flag(*dev, "allowStereo", true))
        out.aacCmMask |= AAC_CM_STEREO;
    if (Flag(*dev, "allowMono", false))
        out.aacCmMask |= AAC_CM_MONO;
    if (const Json *h = dev->Get("holdSeconds"); h && h->type == Json::Number && h->n >= 1 && h->n <= 600)
        out.holdSeconds = (int)h->n;
    if (const Json *ab = dev->Get("aacBitrate"); ab && ab->type == Json::Number && ab->n >= 0 && ab->n <= 320000)
        out.aacBitrate = (uint32_t)ab->n;
    if (const Json *bm = dev->Get("aacBitrateMode")) {
        if (bm->type == Json::Number && bm->n >= 0 && bm->n <= 5)
            out.aacBitrateMode = (uint8_t)bm->n;
        else if (bm->type == Json::String) {
            if (bm->s == "VBR")
                out.aacBitrateMode = 3;
            else if (bm->s == "ABR")
                out.aacBitrateMode = 1;
            else if (bm->s.size() == 4 && bm->s.rfind("VBR", 0) == 0)
                out.aacBitrateMode = (uint8_t)std::clamp(bm->s[3] - '0', 1, 5);
            else
                out.aacBitrateMode = 0;
        }
    }
    if (const Json *pb = dev->Get("aacPeakBitrate"); pb && pb->type == Json::Number && pb->n >= 0 && pb->n <= 1000000)
        out.aacPeakBitrate = (uint32_t)pb->n;
    if (const Json *bw = dev->Get("aacBandwidth"); bw && bw->type == Json::Number && bw->n >= 0 && bw->n <= 96000)
        out.aacBandwidth = (uint32_t)bw->n;
    out.aacAfterburner = Flag(*dev, "aacAfterburner", true);
    if (!out.aacFreqMask || !out.aacCmMask) {
        note = "settings allow no rate or channel mode, using defaults";
        out = DeviceSettings();
        return false;
    }
    note = "settings loaded for " + address;
    return true;
}

a2dp_prefs ToPrefs(const DeviceSettings &s)
{
    a2dp_prefs p;
    a2dp_prefs_default(&p);
    p.allow_ldac = 0; /* AAC-only build: LDAC is not negotiated */
    p.allow_aac = s.aac;
    p.aac_freq_mask = s.aacFreqMask;
    p.aac_cm_mask = s.aacCmMask;
    uint32_t pref = s.aacPreferredRate;
    if (pref && !(s.aacFreqMask & a2dp_aac_rate_to_freq(pref)))
        pref = 0; /* preferred rate is not allowed: pick the highest allowed instead */
    p.aac_pref_rate = pref ? pref : (s.aacFreqMask & AAC_FREQ_48000) ? 48000 : 44100;
    p.aac_bitrate = s.aacBitrate;
    p.aac_vbr = s.aacBitrateMode != 0;
    return p;
}

bool SameLinkPrefs(const DeviceSettings &a, const DeviceSettings &b)
{
    // CBR <-> VBR and the preferred sampling frequency are part of the
    // negotiated AAC configuration, so they need a fresh AVDTP setup; the VBR
    // level itself is encoder-only.
    bool vbrA = a.aacBitrateMode != 0, vbrB = b.aacBitrateMode != 0;
    return a.aac == b.aac && a.aacFreqMask == b.aacFreqMask && a.aacPreferredRate == b.aacPreferredRate &&
           a.aacCmMask == b.aacCmMask && vbrA == vbrB;
}

long long SettingsStamp()
{
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA((DataRoot() + "\\settings.json").c_str(), GetFileExInfoStandard, &fa))
        return 0;
    return (long long)fa.ftLastWriteTime.dwHighDateTime << 32 | fa.ftLastWriteTime.dwLowDateTime;
}

bool ConfigMatches(const a2dp_prefs &prefs, const LinkInfo &link)
{
    if (link.codec == "AAC")
        return prefs.allow_aac && (a2dp_aac_rate_to_freq(link.sampleRate) & prefs.aac_freq_mask) &&
               (link.aac.channels & prefs.aac_cm_mask);
    if (link.codec == "SBC")
        return true; /* fallback: the sink may not support AAC */
    return false;
}

std::string LinkChannelMode(const LinkInfo &link)
{
    if (link.codec == "AAC")
        return link.aac.channels == AAC_CM_MONO ? "Mono" : "Stereo";
    if (link.codec == "SBC")
        return link.sbc.cm == SBC_CM_JOINT ? "Joint Stereo" : link.sbc.cm == SBC_CM_STEREO ? "Stereo"
             : link.sbc.cm == SBC_CM_DUAL ? "Dual Channel" : "Mono";
    return "—";
}

std::string ChannelModeName(uint8_t cm)
{
    return cm == LDAC_CM_MONO ? "Mono" : cm == LDAC_CM_DUAL ? "Dual Channel" : "Stereo";
}

static std::string StatusFile(const std::string &address)
{
    std::string name = address;
    for (char &c : name)
        if (c == ':')
            c = '-';
    return DataRoot() + "\\status\\" + name + ".json";
}

static const char *AacObjectName(uint8_t object_type)
{
    if (object_type & AAC_OBJECT_MPEG4_LC)
        return "MPEG-4 AAC-LC";
    if (object_type & AAC_OBJECT_MPEG2_LC)
        return "MPEG-2 AAC-LC";
    return "";
}

void WriteStatus(const std::string &address, const LinkInfo &link, int bitDepth, int kbps, const SessionInfo &s)
{
    static const char *avrcp[] = { "none", "closed", "opening", "connected", "absoluteVolume", "noAbsoluteVolume" };
    CreateDirectoryA(DataRoot().c_str(), nullptr);
    CreateDirectoryA((DataRoot() + "\\status").c_str(), nullptr);
    std::string path = StatusFile(address), tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f)
        return;
    const bool aac = link.codec == "AAC";
    const char *aacObject = aac ? AacObjectName(link.aac.object_type) : "";
    const char *aacChannels = aac ? (link.aac.channels == AAC_CM_MONO ? "Mono" : "Stereo") : "";
    const unsigned aacRate = aac ? link.sampleRate : 0;
    const unsigned aacBitrate = aac ? link.aac.bitrate / 1000 : 0;
    fprintf(f, "{ \"codec\": \"%s\", \"channelMode\": \"%s\", \"sampleRate\": %u, \"bitDepth\": %d, \"bitrateKbps\": %d,\n"
               "  \"measuredBitrateKbps\": %d,\n"
               "  \"aacObjectType\": \"%s\", \"aacSamplingFrequency\": %u, \"aacChannels\": \"%s\",\n"
               "  \"aacVbr\": %s, \"aacBitrateKbps\": %u,\n"
               "  \"streaming\": %s, \"quality\": \"%s\", \"droppedPackets\": %llu,\n"
               "  \"avrcp\": \"%s\", \"absoluteVolume\": %s, \"volumeDb\": %.1f, \"muted\": %s }\n",
            link.codec.c_str(), LinkChannelMode(link).c_str(), link.sampleRate, bitDepth, kbps, s.measuredKbps,
            aacObject, aacRate, aacChannels, aac && link.aac.vbr ? "true" : "false", aacBitrate,
            s.streaming ? "true" : "false", s.quality.c_str(), s.dropped,
            s.avrcp >= 0 && s.avrcp < 6 ? avrcp[s.avrcp] : "unknown", s.absoluteVolume ? "true" : "false", s.volumeDb,
            s.muted ? "true" : "false");
    fclose(f);
    MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

void ClearStatus(const std::string &address)
{
    DeleteFileA(StatusFile(address).c_str());
}

uint64_t ParseAddress(const std::string &text)
{
    uint64_t a = 0;
    int digits = 0;
    for (char c : text) {
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0)
            continue;
        a = a << 4 | (uint64_t)v;
        digits++;
    }
    return digits == 12 ? a : 0;
}

std::string FormatAddress(uint64_t a)
{
    char buf[18];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)(a >> 40 & 0xFF), (unsigned)(a >> 32 & 0xFF),
             (unsigned)(a >> 24 & 0xFF), (unsigned)(a >> 16 & 0xFF), (unsigned)(a >> 8 & 0xFF), (unsigned)(a & 0xFF));
    return buf;
}
