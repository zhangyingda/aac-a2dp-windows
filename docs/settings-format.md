# 设置和状态文件格式

设置程序 `AacConfig` 写入，编码服务 `AacSvc` 读取；服务每秒检查一次文件修改时间，编码参数可在播放中实时应用。CBR↔VBR、首选采样率以及采样率/声道切换会重新建立 AVDTP 流（VBR 位和采样率属于 AAC 配置）；VBR 等级、目标码率、峰值码率、带宽和 afterburner 不中断。

## `%ProgramData%\AacA2dp\settings.json`

```json
{
  "devices": {
    "60:BE:C4:73:9F:56": {
      "driver": "Aac",
      "allowMono": false,
      "allowStereo": true,
      "rate44": true,
      "rate48": true,
      "aacPreferredRate": 0,
      "aacBitrate": 256000,
      "aacBitrateMode": 0,
      "aacPeakBitrate": 0,
      "aacBandwidth": 0,
      "aacAfterburner": true,
      "holdSeconds": 3
    }
  }
}
```

| 字段 | 含义 |
|---|---|
| `codec` | 省略或 `"AAC"` 表示 AAC（默认）；`"SBC"` 只用于兜底调试 |
| `allowMono` / `allowStereo` | 允许 A2DP 协商单声道/立体声；至少保留一个 |
| `rate44` / `rate48` | 允许 44.1 / 48 kHz；至少保留一个 |
| `aacPreferredRate` | AAC 首选采样率：`0` = 自动（允许时优先 48 kHz），`44100`，或 `48000`。首选值不在允许范围时自动回退到允许的最高采样率 |
| `aacBitrate` | 目标码率（bit/s），0 = 使用耳机/连接允许的最大值。上限受 A2DP 协商值和 320000 限制 |
| `aacBitrateMode` | FDK AAC 码率模式：`0` = CBR，`1`..`5` = VBR 等级；也接受 `"CBR"`、`"VBR1"`..`"VBR5"`、`"ABR"` |
| `aacPeakBitrate` | VBR 峰值码率（bit/s），0 = 编码器默认 |
| `aacBandwidth` | 音频带宽（Hz），0 = 编码器默认 |
| `aacAfterburner` | FDK AAC afterburner 开关 |
| `holdSeconds` | 最后一个声音结束后保持 A2DP 流的时间（1–600 秒，默认 3） |

`driver`、`ok` 等显示字段会被忽略。缺少设备时使用默认值（AAC、44.1/48、首选 0、立体声、码率 0、CBR、afterburner 开、hold 3 秒）。

## `%ProgramData%\AacA2dp\status\<AA-BB-CC-DD-EE-FF>.json`

服务每秒写一次，会话结束时删除。设置程序每秒读取；超过 5 秒未更新就视为无数据。

```json
{
  "codec": "AAC",
  "channelMode": "Stereo",
  "sampleRate": 48000,
  "bitDepth": 16,
  "bitrateKbps": 256,
  "measuredBitrateKbps": 256,
  "aacObjectType": "MPEG-4 AAC-LC",
  "aacSamplingFrequency": 48000,
  "aacChannels": "Stereo",
  "aacVbr": false,
  "aacBitrateKbps": 256,
  "streaming": true,
  "quality": "CBR 256k",
  "droppedPackets": 0,
  "avrcp": "absoluteVolume",
  "absoluteVolume": true,
  "volumeDb": -17.8,
  "muted": false
}
```

| 字段 | 含义 |
|---|---|
| `codec` | `AAC` 或 `SBC`（SBC 为 AAC 被拒绝时的自动兜底） |
| `bitDepth` | 编码器输入 PCM 位深（16；不是 A2DP 协商位深） |
| `bitrateKbps` | 当前编码器标称码率（编码目标） |
| `measuredBitrateKbps` | 最近一个状态间隔内实测的编码载荷码率（不含 RTP 头），CBR 会围绕目标小幅波动，VBR 会随内容变化 |
| `aacObjectType` | 协商的 A2DP AAC 对象类型：`MPEG-4 AAC-LC` 或 `MPEG-2 AAC-LC`；SBC 时为空 |
| `aacSamplingFrequency` | 协商的 A2DP AAC 采样率（44100/48000）；SBC 时 0 |
| `aacChannels` | 协商的 A2DP AAC 声道：`Mono`/`Stereo`；SBC 时为空 |
| `aacVbr` | 协商的 A2DP AAC VBR 位；SBC 时为 false |
| `aacBitrateKbps` | 协商的 A2DP AAC 码率上限（kbps）；SBC 时 0 |
| `streaming` | A2DP 媒体流是否处于 START |
| `quality` | AAC 当前码率模式/标称码率（如 `CBR 256k`、`VBR3 192k`），SBC 为 `bp<bitpool>` |
| `droppedPackets` | 会话期间未能交给驱动的包数 |
| `avrcp` | `none`、`closed`、`opening`、`connected`、`absoluteVolume`、`noAbsoluteVolume` |
| `absoluteVolume` / `volumeDb` / `muted` | 当前音量及其控制端（耳机 AVRCP 或服务） |

服务状态（运行、停止、未安装）由设置程序直接向 Windows 服务管理器查询。
