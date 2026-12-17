using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.Windows.Data;
using System.Windows.Threading;

namespace AacConfig;

public enum Page { Device, About, Faq }

public sealed class MainViewModel : Observable
{
    private BtAudioDevice? _selected;
    private Page _page = Page.Device;
    private string _message = "";
    private bool _loading = true;
    private readonly DispatcherTimer _statusTimer;

    public ObservableCollection<BtAudioDevice> Devices { get; } = new();

    public MainViewModel()
    {
        SettingsStore.Load();
        // The encoder service rewrites the status file while streaming; poll it.
        _statusTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _statusTimer.Tick += (_, _) => RaiseStatus();
        _statusTimer.Start();
    }

    public BtAudioDevice? Selected
    {
        get => _selected;
        set
        {
            if (!Set(ref _selected, value))
                return;
            Page = Page.Device;
            Message = "";
            Raise(nameof(HasDevice));
            RaiseStatus();
        }
    }

    public bool HasDevice => _selected is not null;
    public bool Loading { get => _loading; private set { Set(ref _loading, value); Raise(nameof(NoDevices)); } }
    public bool NoDevices => !Loading && Devices.Count == 0;

    public Page Page
    {
        get => _page;
        set
        {
            if (Set(ref _page, value))
            {
                Raise(nameof(ShowDevice));
                Raise(nameof(ShowAbout));
                Raise(nameof(ShowFaq));
            }
        }
    }

    public bool ShowDevice => Page == Page.Device;
    public bool ShowAbout => Page == Page.About;
    public bool ShowFaq => Page == Page.Faq;

    public string Message { get => _message; set => Set(ref _message, value); }

    public string SettingsPath => Path.Combine(SettingsStore.Root, "settings.json");

    // ---- current state ------------------------------------------------------

    private LinkStatus? _status;
    private string _serviceState = "";
    // a status file the service stopped updating (it writes one a second) is not current
    private LinkStatus? Status => _status is { } s && DateTime.UtcNow - s.Written < TimeSpan.FromSeconds(5) ? s : null;
    public bool HasStatus => Status is not null;
    public string ServiceState => _serviceState;
    public string StatusStreaming => Status is { } s ? (s.Streaming ? "正在传输" : "暂停（无声音）") : "—";
    public string StatusQuality => Status is { } s && s.Quality.Length > 0 ? s.Quality : "—";
    public string StatusVolume => Status is { } s
        ? (s.Muted ? "静音" : $"{s.VolumeDb:0.0} dB") + (s.AbsoluteVolume ? "，耳机端（AVRCP）" : "，服务端")
        : "—";
    public string StatusAvrcp => Status?.Avrcp switch
    {
        null => "—",
        "absoluteVolume" => "已连接，绝对音量",
        "noAbsoluteVolume" => "已连接，无绝对音量",
        "connected" => "已连接",
        "opening" => "连接中",
        "closed" => "未连接",
        "none" => "没有 AVRCP 设备",
        var other => other,
    };
    public string StatusDropped => Status is { } s ? s.DroppedPackets.ToString(CultureInfo.CurrentCulture) : "—";
    public string StatusCodec => Status?.Codec ?? "—";
    public string StatusChannelMode => Status?.ChannelMode ?? "—";
    public string StatusSampleRate => Status is { } s ? FormatRate(s.SampleRate) : "—";
    public string StatusBitDepth => Status is { } s ? $"{s.BitDepth} bit" : "—";
    public string StatusBitrate => Status is { } s ? $"{s.BitrateKbps} kbps" : "—";
    public string StatusMeasuredBitrate => Status is { } s && s.MeasuredBitrateKbps > 0 ? $"{s.MeasuredBitrateKbps} kbps" : "—";

    // A2DP AAC negotiated configuration; the group is shown only while AAC is active.
    public bool StatusIsAac => Status?.Codec == "AAC";
    public string StatusAacObjectType => Status is { } s && s.AacObjectType.Length > 0 ? s.AacObjectType : "—";
    public string StatusAacSamplingFrequency =>
        Status is { } s && s.AacSamplingFrequency > 0 ? FormatRate(s.AacSamplingFrequency) : "—";
    public string StatusAacChannels => Status is { } s
        ? s.AacChannels == "Mono" ? "单声道" : s.AacChannels == "Stereo" ? "立体声" : "—"
        : "—";
    public string StatusAacVbr => Status is { } s && s.AacObjectType.Length > 0 ? (s.AacVbr ? "是" : "否") : "—";
    public string StatusAacBitrate => Status is { } s && s.AacBitrateKbps > 0 ? $"{s.AacBitrateKbps} kbps" : "—";
    public string StatusSbcFallback => Status is { } s
        ? s.Codec == "SBC" ? "当前使用 SBC 兜底" : s.Codec == "AAC" ? "可用（AAC 失败时自动切换）" : "—"
        : "—";

    private static string FormatRate(int hz) =>
        (hz / 1000.0).ToString(hz % 1000 == 0 ? "0" : "0.0", CultureInfo.InvariantCulture) + " kHz";

    private void RaiseStatus()
    {
        _status = _selected is null ? null : SettingsStore.ReadStatus(_selected.AddressText);
        _serviceState = EncoderService.State();
        foreach (var p in new[] { nameof(HasStatus), nameof(StatusCodec), nameof(StatusChannelMode),
                                  nameof(StatusSampleRate), nameof(StatusBitDepth), nameof(StatusBitrate),
                                  nameof(StatusMeasuredBitrate), nameof(ServiceState), nameof(StatusStreaming), nameof(StatusQuality),
                                  nameof(StatusVolume), nameof(StatusAvrcp), nameof(StatusDropped),
                                  nameof(StatusIsAac), nameof(StatusAacObjectType), nameof(StatusAacSamplingFrequency),
                                  nameof(StatusAacChannels), nameof(StatusAacVbr), nameof(StatusAacBitrate),
                                  nameof(StatusSbcFallback) })
            Raise(p);
    }

    // ---- actions ------------------------------------------------------------

    public async Task RefreshDevicesAsync()
    {
        Loading = true;
        var keep = _selected?.Address;
        try
        {
            var found = await BluetoothAudioDevices.FindPairedAsync();
            foreach (var d in Devices)
                d.Settings.PropertyChanged -= OnSettingsChanged;
            Devices.Clear();
            foreach (var (name, address, connected) in found)
            {
                var dev = new BtAudioDevice
                {
                    Name = name,
                    Address = address,
                    Connected = connected,
                    Settings = SettingsStore.For(BtAudioDevice.FormatAddress(address)),
                };
                dev.Settings.PropertyChanged += OnSettingsChanged;
                Devices.Add(dev);
            }
            Selected = Devices.FirstOrDefault(d => d.Address == keep) ?? Devices.FirstOrDefault();
        }
        catch (Exception ex)
        {
            Message = "无法获取蓝牙音频设备列表：" + ex.Message;
        }
        finally
        {
            Loading = false;
        }
    }

    private void OnSettingsChanged(object? sender, PropertyChangedEventArgs e)
    {
        try
        {
            SettingsStore.Save();
            Message = $"设置已保存：{SettingsPath}";
        }
        catch (Exception ex)
        {
            Message = "保存设置失败：" + ex.Message;
        }
    }

    public void ApplyPreset()
    {
        if (_selected is null)
            return;
        _selected.Settings.ApplyPreset();
        OnSettingsChanged(null, new PropertyChangedEventArgs(null));
    }

    public void Reconnect()
    {
        if (_selected is null)
            return;
        OnSettingsChanged(null, new PropertyChangedEventArgs(null));
        Message = "设置已保存。服务会在一秒内应用：采样率/声道以及 CBR↔VBR 切换会重新与耳机协商；目标码率、VBR 等级、峰值码率、带宽和 afterburner 不中断。";
    }
}

/// <summary>Binds a RadioButton to one value of an enum property.</summary>
public sealed class EnumEqualsConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture) =>
        value?.ToString() == parameter?.ToString();

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) =>
        value is true ? Enum.Parse(targetType, (string)parameter) : Binding.DoNothing;
}

public sealed class InverseBoolToVisibilityConverter : IValueConverter
{
    public object Convert(object value, Type targetType, object parameter, CultureInfo culture) =>
        value is true ? System.Windows.Visibility.Collapsed : System.Windows.Visibility.Visible;

    public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture) => Binding.DoNothing;
}
