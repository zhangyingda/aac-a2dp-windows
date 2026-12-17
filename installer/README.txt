AAC A2DP
========

Windows 蓝牙 A2DP 源驱动（只保留 AAC，SBC 作为兜底）：内核驱动 AacA2dp
（AVDTP/L2CAP、ACX 音频端点、AVRCP），用户态编码服务 AacSvc（FDK AAC），
以及 WPF 设置程序 AacConfig。设置程序可切换 44.1/48 kHz 首选采样率；
连接后显示 A2DP AAC 协商结果（对象类型、采样率、声道、VBR、码率）
以及实测 AAC 码率（VBR 时会随内容变化），AAC 被耳机拒绝时显示自动回退到 SBC。

当前 INF 支持 AirPods Pro（VID 0x004C, PID 0x200E）；其他耳机需要把
A2DP 硬件 ID 加到 driver\AacA2dp.inf 的 [AacA2dp.NT...] 段。
要求：Windows 11 22H2 或更高版本（x64）。

安装
  1. 在 Windows 设置 → 蓝牙和设备 中配对耳机。
  2. 运行 install.cmd，并同意管理员权限请求。
  声音设备里会出现「耳机（<耳机名称>）」。
  设置程序：开始菜单 → AAC A2DP。

本构建的驱动使用测试证书签名。Windows 只有在测试签名模式下才会加载它，
是否开启由你决定：管理员命令行执行
    bcdedit /set testsigning on
然后重启。Secure Boot 开启时需要先在 UEFI 中关闭。安装程序不会自己修改
启动设置；如果测试签名没开，它会停止并给出提示。

卸载
  设置 → 应用 → AAC A2DP → 卸载，或运行 uninstall.cmd。
  耳机会回到 Windows 驱动。设置保留在 %ProgramData%\AacA2dp
  （uninstall.ps1 -RemoveSettings 连设置一起删除）。
  卸载不会关闭测试模式：bcdedit /set testsigning off。

安装后如果 Windows 提示需要重启，请重启一次，让新的驱动包生效（PnP 返回
3010 时会提示）。重启后重新连接耳机即可。

本包已在 AirPods Pro 上验证：AAC 48 kHz 立体声、256 kbps CBR，AVDTP STREAMING，
媒体包 0 失败 / 0 丢弃；播放中把目标码率从 256 改到 128、192 kbps 成功，未断开
A2DP。把模式从 CBR 切到 VBR3 会重新协商 AAC 配置，随后 VBR3 256 kbps 正常传输；
从 VBR 切回 CBR 也会重连（有一次连接超时，服务自动重试后恢复）。
峰值码率/带宽/afterburner 和 VBR 等级由 FDK 使用，耳机实际接受的 AAC 配置以连接时
协商结果为准。

服务日志：%ProgramData%\AacA2dp\aacsvc.log
状态：  "%ProgramFiles%\AacA2dp\aacsvc.exe" status

AAC 专利许可由 Via LA 管理；FDK AAC 的许可证见包内 FDK-AAC-NOTICE.txt。
