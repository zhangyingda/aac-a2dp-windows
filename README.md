# AAC A2DP for Windows

An open-source AAC-only replacement for the Windows Bluetooth audio source
(`BthA2dp`). It streams AAC-LC to headphones, with SBC kept as the mandatory
A2DP fallback. The driver/ACX/AVRCP shell comes from
[ldac-a2dp-windows](https://github.com/yariktop133/ldac-a2dp-windows); the AAC
protocol work, LATM packetisation and encoder are new. See
[open-a2dp](https://github.com/RafiMota/open-a2dp) for the AAC reference work.

## What it does

- **Kernel driver** (`driver/AacA2dp`, KMDF + ACX):
  - takes over the headphones' A2DP device and runs AVDTP over L2CAP itself;
  - is the Windows audio endpoint for the headphones (ACX render circuit);
  - implements AVRCP absolute volume and the headphone buttons as media keys.
- **Encoder service** (`aacsvc.exe`, user mode): reads the endpoint, encodes
  AAC-LC with **FDK AAC**, wraps each access unit in LATM and sends A2DP media
  packets through the driver. SBC is used only if AAC cannot be negotiated.
- **Settings utility** (`AacConfig.exe`, WPF): per-device AAC allowed sample
  rates, preferred sample rate (44.1/48/auto), channel mode, target bitrate,
  FDK bitrate mode (CBR/VBR1-5), peak bitrate, bandwidth, afterburner, hold
  time; plus live status (codec, bitrate, quality, AVRCP, volume, service) and
  the negotiated A2DP AAC configuration (object type, sampling frequency,
  channels, VBR, bitrate) while AAC is active. It also shows the measured AAC
  payload bitrate, which varies with VBR content; SBC fallback is shown when
  AAC was rejected by the headset.
- **Installer**: `install.cmd` / `uninstall.cmd`.

## AAC features

- AAC-LC, 44.1 / 48 kHz, mono / stereo.
- Target bitrate up to 320 kbit/s (capped by what the headset advertises).
- CBR and VBR levels 1-5, peak bitrate, audio bandwidth and afterburner.
- **Live parameter change**: changing the target bitrate, VBR level (1-5),
  peak bitrate, bandwidth or afterburner updates the running FDK encoder; the
  next media packet uses the new parameter.
- Sample-rate/channel changes, preferred 44.1/48 kHz selection and CBR↔VBR
  switches are renegotiated with the headset (the VBR bit and sampling
  frequency are part of the AAC codec configuration). SBC remains the automatic
  fallback when the headset rejects AAC.

## Status

- User-mode AAC path (FDK encoder, LATM, RTP, live bitrate change) is built and
  covered by the `service_tests` encoder test.
- The KMDF driver builds and its INF includes AirPods Pro
  (`VID 0x004C`, `PID 0x200E`).
- **Validated on AirPods Pro**: the driver bound to the headphone's A2DP
  devnode, the service negotiated AAC 48 kHz stereo (MTU 1023), streamed
  256 kbps CBR with AVDTP STREAMING and no failed/dropped media packets, and
  the live target-bitrate change took effect (256 -> 128 -> 192 kbps) without
  a disconnect.
- CBR -> VBR renegotiates the AAC configuration and produced a VBR3 256 kbps
  stream. Switching back to CBR also reconnects (one negotiation timed out,
  then the service's automatic retry connected). Peak bitrate, bandwidth,
  afterburner and VBR levels are passed to FDK; what the headset accepts is
  visible in the AAC configuration negotiated at connect time.
- The settings utility lists the paired AirPods, shows the live AAC status and
  writes the per-device settings. The package's driver still needs one reboot
  after installation to activate the newest driver package.
- AirPods Pro is the reference device. Other headsets need their A2DP hardware
  ID added to `driver/AacA2dp/AacA2dp.inx`.

## Test-signed driver

The driver is signed with a self-made test certificate. With Secure Boot on,
Windows refuses test-signed kernel drivers. To use this build:

1. turn Secure Boot off in UEFI;
2. run `bcdedit /set testsigning on` as administrator and reboot;
3. run `install.cmd` from the package.

The installer never changes boot settings itself. Test mode lowers boot-time
protection; some anti-cheat software refuses to run with it. Undo: uninstall,
`bcdedit /set testsigning off`, Secure Boot on.

## Building

Requirements:

- Windows 11;
- Visual Studio 2022 (or 2026) with C++ desktop tools, WDK 26100 or later,
  and the "Windows Driver Kit" Visual Studio integration;
- CMake and Ninja;
- .NET 10 SDK for the WPF settings utility.

```bat
build.cmd                     :: service, protocol core, tests
build_driver.cmd Release      :: the KMDF driver
powershell -ExecutionPolicy Bypass -File tools\package\make-package.ps1
```

The package script builds the service, driver, and a self-contained
`AacConfig.exe`, then lays out the installer package under
`build\package\AacA2dp-<version>`.

FDK AAC is vendored in `third_party/fdk-aac` (version 2.0.3). Its license is in
`third_party/fdk-aac/NOTICE`. AAC patent licensing (Via LA) is separate; see
`NOTICE`.

## License

Apache License 2.0 for this repository's code, except third-party components
which keep their own licenses. See `LICENSE`, `NOTICE`, and
`third_party/fdk-aac/NOTICE`.

## 中文摘要

这是一个只保留 AAC 的 Windows A2DP 源驱动：内核驱动负责 AVDTP、L2CAP、ACX
音频端点和 AVRCP；用户态服务用 FDK AAC 编码 AAC-LC，按 A2DP 的 LATM 格式打包；
SBC 只作为耳机不支持 AAC 时的兜底。设置程序可以改采样率、声道、目标码率、CBR/VBR
模式、峰值码率、带宽和 afterburner，码率等编码参数可以在播放中实时切换。

当前用户态 AAC 链路和驱动都已编译通过，参考设备是 AirPods Pro。驱动目前是测试签名，
使用前需要关闭 Secure Boot、执行 `bcdedit /set testsigning on` 并重启。AAC 有独立的
专利许可（Via LA），FDK AAC 的许可证在 `third_party/fdk-aac/NOTICE`。
