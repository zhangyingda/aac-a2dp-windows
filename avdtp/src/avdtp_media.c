#include "avdtp_media.h"

#include <string.h>

void avdtp_media_init(avdtp_media_stream *s, uint32_t ssrc)
{
    s->seq = 0;
    s->timestamp = 0;
    s->ssrc = ssrc ? ssrc : 1;
    s->payload_type = AVDTP_RTP_PT_DYNAMIC;
}

static void wr32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

size_t avdtp_media_packet(avdtp_media_stream *s, uint8_t *out, size_t mtu,
                          const uint8_t *frames, size_t len, unsigned nframes, uint32_t samples)
{
    if (nframes == 0 || nframes > 15 || len + A2DP_MEDIA_HDR_LEN > mtu)
        return 0;

    out[0] = 0x80; /* V=2, P=0, X=0, CC=0 */
    out[1] = s->payload_type & 0x7F;
    out[2] = (uint8_t)(s->seq >> 8);
    out[3] = (uint8_t)s->seq;
    wr32be(out + 4, s->timestamp);
    wr32be(out + 8, s->ssrc);
    out[12] = (uint8_t)(nframes & 0x0F);
    memcpy(out + A2DP_MEDIA_HDR_LEN, frames, len);

    s->seq++;
    s->timestamp += samples;
    return len + A2DP_MEDIA_HDR_LEN;
}

/* ---- AAC / LATM --------------------------------------------------------- */

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t bit;
    int overflow;
} bitw;

static void put_bits(bitw *w, uint32_t v, unsigned n)
{
    while (n--) {
        size_t byte = w->bit >> 3;
        if (byte >= w->cap) {
            w->overflow = 1;
            return;
        }
        if ((w->bit & 7) == 0)
            w->buf[byte] = 0;
        if ((v >> n) & 1)
            w->buf[byte] |= (uint8_t)(0x80 >> (w->bit & 7));
        w->bit++;
    }
}

static int aac_freq_index(uint32_t rate)
{
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                      22050, 16000, 12000, 11025, 8000, 7350 };
    size_t i;
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
        if (rates[i] == rate)
            return (int)i;
    return -1;
}

size_t avdtp_latm_write(uint8_t *out, size_t cap, const uint8_t *au, size_t au_len,
                        uint32_t sample_rate, uint8_t channels)
{
    bitw w = { out, cap, 0, 0 };
    int fi = aac_freq_index(sample_rate);

    if (!out || !au || channels < 1 || channels > 2)
        return 0;

    put_bits(&w, 0, 1);              /* useSameStreamMux = 0 */
    put_bits(&w, 0, 1);              /* audioMuxVersion = 0 */
    put_bits(&w, 1, 1);              /* allStreamsSameTimeFraming */
    put_bits(&w, 0, 6);              /* numSubFrames = 0 */
    put_bits(&w, 0, 4);              /* numProgram = 0 */
    put_bits(&w, 0, 3);              /* numLayer = 0 */
    put_bits(&w, 2, 5);              /* audioObjectType = AAC LC */
    if (fi >= 0) {
        put_bits(&w, (uint32_t)fi, 4);
    } else {
        put_bits(&w, 0x0F, 4);
        put_bits(&w, sample_rate, 24);
    }
    put_bits(&w, channels, 4);       /* channelConfiguration */
    put_bits(&w, 0, 1);              /* GASpecificConfig: frameLengthFlag */
    put_bits(&w, 0, 1);              /* dependsOnCoreCoder */
    put_bits(&w, 0, 1);              /* extensionFlag */
    put_bits(&w, 0, 3);              /* frameLengthType = 0 */
    put_bits(&w, 0xFF, 8);           /* latmBufferFullness: variable rate */
    put_bits(&w, 0, 1);              /* otherDataPresent */
    put_bits(&w, 0, 1);              /* crcCheckPresent */

    /* PayloadLengthInfo() */
    size_t left = au_len;
    while (left >= 255) {
        put_bits(&w, 255, 8);
        left -= 255;
    }
    put_bits(&w, (uint32_t)left, 8);
    size_t i;
    for (i = 0; i < au_len; i++)
        put_bits(&w, au[i], 8);

    while (w.bit & 7)
        put_bits(&w, 0, 1);
    return w.overflow ? 0 : (w.bit >> 3);
}

size_t avdtp_media_packet_aac(avdtp_media_stream *s, uint8_t *out, size_t mtu,
                              const uint8_t *latm, size_t len, uint32_t samples)
{
    if (len == 0 || len + AVDTP_RTP_HDR_LEN > mtu)
        return 0;

    out[0] = 0x80; /* V=2, P=0, X=0, CC=0 */
    out[1] = (uint8_t)(0x80 | (s->payload_type & 0x7F)); /* marker: complete AU */
    out[2] = (uint8_t)(s->seq >> 8);
    out[3] = (uint8_t)s->seq;
    wr32be(out + 4, s->timestamp);
    wr32be(out + 8, s->ssrc);
    memcpy(out + AVDTP_RTP_HDR_LEN, latm, len);
    s->seq++;
    s->timestamp += samples;
    return len + AVDTP_RTP_HDR_LEN;
}
