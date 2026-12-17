/*
 * Interface between the AacA2dp kernel driver and the user-mode encoder service.
 * Shared by both sides: keep it plain C with fixed-size types.
 *
 * The driver configures the stream on its own when the device starts (default
 * preferences) and accepts AVDTP channels the sink opens itself.
 *
 * Flow: open the device interface -> IOCTL_AACA2DP_CONNECT (preferences) ->
 * poll IOCTL_AACA2DP_GET_STATUS until Streaming/Open -> IOCTL_AACA2DP_START ->
 * one IOCTL_AACA2DP_SEND_MEDIA per complete A2DP media packet (RTP header +
 * media payload header + codec frames). A SEND_MEDIA request completes when the
 * packet has been handed to the controller, so the number of requests the
 * service keeps in flight is its TX queue depth (input for LDAC ABR).
 */
#ifndef AACA2DP_PUBLIC_H
#define AACA2DP_PUBLIC_H

/* {365d7148-308e-4162-924f-06c40d52b82e} */
DEFINE_GUID(GUID_DEVINTERFACE_AACA2DP,
    0x365d7148, 0x308e, 0x4162, 0x92, 0x4f, 0x06, 0xc4, 0x0d, 0x52, 0xb8, 0x2e);

#define AACA2DP_IOCTL(fn, access) CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800 + (fn), METHOD_BUFFERED, access)

/* Status needs a handle opened for reading; anything that changes the link
 * or sends audio needs one opened for writing. */
#define IOCTL_AACA2DP_CONNECT    AACA2DP_IOCTL(0, FILE_WRITE_ACCESS) /* in: AACA2DP_PREFS */
#define IOCTL_AACA2DP_DISCONNECT AACA2DP_IOCTL(1, FILE_WRITE_ACCESS)
#define IOCTL_AACA2DP_START      AACA2DP_IOCTL(2, FILE_WRITE_ACCESS)
#define IOCTL_AACA2DP_SUSPEND    AACA2DP_IOCTL(3, FILE_WRITE_ACCESS)
#define IOCTL_AACA2DP_GET_STATUS AACA2DP_IOCTL(4, FILE_READ_ACCESS)  /* out: AACA2DP_STATUS */
#define IOCTL_AACA2DP_SEND_MEDIA AACA2DP_IOCTL(5, FILE_WRITE_ACCESS) /* in: one media packet */
#define IOCTL_AACA2DP_READ_PCM   AACA2DP_IOCTL(6, FILE_READ_ACCESS)  /* out: AACA2DP_PCM_HEADER + PCM */

#define AACA2DP_MAX_INFLIGHT_MEDIA 32

/* Mirrors a2dp_prefs (avdtp/include/a2dp_codec.h); masks use the LDAC_FREQ_* /
 * LDAC_CM_* bits for LDAC and AAC_FREQ_* / AAC_CM_* for AAC. */
typedef struct _AACA2DP_PREFS {
    UINT8 AllowLdac;
    UINT8 LdacFreqMask;
    UINT8 LdacChannelModeMask;
    UINT8 Reserved;
    UINT32 LdacPreferredRate;
    UINT32 SbcPreferredRate;
    UINT8 AllowAac;
    UINT8 AacVbr;
    UINT16 AacFreqMask;
    UINT8 AacChannelModeMask;
    UINT8 Reserved1[3];
    UINT32 AacPreferredRate;
    UINT32 AacBitrate;
} AACA2DP_PREFS;

typedef enum _AACA2DP_CODEC {
    AacA2dpCodecNone = 0,
    AacA2dpCodecSbc = 1,
    AacA2dpCodecLdac = 2,
    AacA2dpCodecAac = 3,
} AACA2DP_CODEC;

typedef struct _AACA2DP_STATUS {
    UINT32 AvdtpState;        /* avdtp_src_state */
    UINT32 Codec;             /* AACA2DP_CODEC */
    UINT32 SampleRate;
    UINT8 Channels;
    UINT8 LdacChannelMode;    /* LDAC_CM_* */
    UINT8 SbcConfig[4];       /* SBC codec information element when Codec == Sbc */
    UINT8 AacConfig[6];       /* AAC codec information element when Codec == Aac */
    UINT8 ServerRegistered;   /* L2CAP server for sink-initiated AVDTP is active */
    UINT8 SignalingIncoming;  /* the sink (not the driver) opened the signaling channel */
    UINT16 MediaMtu;          /* max media packet the peer accepts, 0 if channel closed */
    UINT16 DelayReport100us;  /* last AVDTP DELAYREPORT from the sink */
    UINT64 RemoteAddress;     /* BTH_ADDR of the headphones */
    UINT32 MediaInFlight;
    INT32 LastError;          /* NTSTATUS of the last failed channel operation */
    UINT64 MediaPacketsSent;
    UINT64 MediaPacketsFailed; /* rejected by the driver (state, size, queue full) or failed in the controller */
    UINT32 PcmSampleRate;     /* endpoint format of the current (or last) render stream, 0 if none yet */
    UINT16 PcmChannels;
    UINT16 PcmBitsPerSample;
    UINT8 PcmRunning;         /* the endpoint stream is running (audio flows) */
    UINT8 PcmOpen;            /* the audio engine has the endpoint stream open (running or paused) */
    UINT8 Reserved2[2];
    UINT32 PcmBuffered;       /* bytes waiting for READ_PCM */
    UINT64 PcmDroppedBytes;   /* overwritten before anyone read them */
    INT32 VolumeLevel;        /* endpoint volume, 1/65536 dB (-63.5..0 dB) */
    UINT8 Muted;
    UINT8 AbsoluteVolume;     /* the headphones apply the volume (AVRCP); else the service must */
    UINT8 AvrcpState;         /* AACA2DP_AVRCP_*: the AVRCP device of the same headphones */
    UINT8 Reserved3;
    INT32 AvrcpLastError;     /* NTSTATUS of the last failed AVCTP channel open */
} AACA2DP_STATUS;

/*
 * Audio rendered to the driver's Windows endpoint (ACX, "Headphones"). Every
 * READ_PCM returns one header followed by whole frames in the endpoint format;
 * it waits while nothing has been rendered since the last read. The driver
 * keeps about 330 ms: if nobody reads, the oldest audio is dropped and the next
 * header carries AACA2DP_PCM_DISCONTINUITY.
 */
#define AACA2DP_PCM_FLOAT         0x0001 /* IEEE float samples, else signed integer */
#define AACA2DP_PCM_DISCONTINUITY 0x0002 /* audio was dropped or the format changed before this block */

typedef struct _AACA2DP_PCM_HEADER {
    UINT32 SampleRate;
    UINT16 Channels;
    UINT16 BitsPerSample;     /* container size */
    UINT16 ValidBits;
    UINT16 Flags;
    UINT32 Bytes;             /* PCM bytes after the header */
} AACA2DP_PCM_HEADER;

#define AACA2DP_AVRCP_NO_DEVICE   0 /* no AVRCP devnode bound to AacA2dp for these headphones */
#define AACA2DP_AVRCP_CLOSED      1 /* no AVCTP channel */
#define AACA2DP_AVRCP_OPENING     2
#define AACA2DP_AVRCP_CONNECTED   3 /* capabilities not known yet */
#define AACA2DP_AVRCP_ABS_VOLUME  4 /* absolute volume in use */
#define AACA2DP_AVRCP_NO_ABS      5 /* connected, the headphones have no absolute volume */

#endif /* AACA2DP_PUBLIC_H */
