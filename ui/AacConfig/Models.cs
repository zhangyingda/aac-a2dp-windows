using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Text.Json.Serialization;

namespace AacConfig;

public abstract class Observable : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected void Raise([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));

    protected bool Set<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return false;
        field = value;
        Raise(name);
        return true;
    }
}

public enum DriverChoice { Microsoft, Aac }

/// <summary>
/// Per-device settings. Serialized to %ProgramData%\AacA2dp\settings.json and read by the
/// encoder service. The service only uses the AAC fields below.
/// </summary>
public sealed class DeviceSettings : Observable
{
    private DriverChoice _driver = DriverChoice.Aac;
    private bool _allowMono;
    private bool _allowStereo = true;
    private bool _rate44 = true, _rate48 = true;
    private int _aacPreferredRate;
    private int _aacBitrate;
    private int _aacBitrateMode;
    private int _aacPeakBitrate;
    private int _aacBandwidth;
    private bool _aacAfterburner = true;
    private int _holdSeconds = 3;

    public DriverChoice Driver { get => _driver; set => Set(ref _driver, value); }

    // "Allow at least one" rules: refuse to clear the last option in a group.
    public bool AllowMono { get => _allowMono; set => SetGuarded(ref _allowMono, value, !value && !AllowStereo); }
    public bool AllowStereo { get => _allowStereo; set => SetGuarded(ref _allowStereo, value, !value && !AllowMono); }

    public bool Rate44 { get => _rate44; set => SetGuarded(ref _rate44, value, !value && RateCount() == 1); }
    public bool Rate48 { get => _rate48; set => SetGuarded(ref _rate48, value, !value && RateCount() == 1); }

    /// <summary>Preferred AAC sampling rate: 0 = automatic, 44100 or 48000. Only used if it is allowed above.</summary>
    public int AacPreferredRate
    {
        get => _aacPreferredRate;
        set
        {
            if (Set(ref _aacPreferredRate, value))
                Raise(nameof(AacPreferredRateIndex));
        }
    }
    [JsonIgnore] public string[] PreferredRateLabels { get; } = ["自动（48 kHz 优先）", "44.1 kHz", "48 kHz"];
    [JsonIgnore] public int AacPreferredRateIndex
    {
        get => _aacPreferredRate == 44100 ? 1 : _aacPreferredRate == 48000 ? 2 : 0;
        set
        {
            int rate = value == 1 ? 44100 : value == 2 ? 48000 : 0;
            if (!Set(ref _aacPreferredRate, rate, nameof(AacPreferredRate)))
                return;
            if (rate == 44100)
                Rate44 = true;
            else if (rate == 48000)
                Rate48 = true;
            Raise(nameof(AacPreferredRateIndex));
        }
    }

    /// <summary>AAC target bitrate in bit/s; 0 = as high as the headset allows.</summary>
    public int AacBitrate { get => _aacBitrate; set => Set(ref _aacBitrate, value); }
    /// <summary>FDK AAC bitrate mode: 0 = CBR, 1..5 = VBR levels.</summary>
    public int AacBitrateMode { get => _aacBitrateMode; set => Set(ref _aacBitrateMode, value); }
    /// <summary>Peak bitrate for VBR, bit/s; 0 = encoder default.</summary>
    public int AacPeakBitrate { get => _aacPeakBitrate; set => Set(ref _aacPeakBitrate, value); }
    /// <summary>Audio bandwidth in Hz; 0 = encoder default.</summary>
    public int AacBandwidth { get => _aacBandwidth; set => Set(ref _aacBandwidth, value); }
    public bool AacAfterburner { get => _aacAfterburner; set => Set(ref _aacAfterburner, value); }

    /// <summary>Seconds the stream stays started after the last sound (3 = as Windows).</summary>
    public int HoldSeconds { get => _holdSeconds; set => Set(ref _holdSeconds, value); }
    [JsonIgnore] public int[] HoldChoices { get; } = [3, 10, 15, 30];
    [JsonIgnore] public string[] BitrateModes { get; } = ["CBR", "VBR1", "VBR2", "VBR3", "VBR4", "VBR5"];

    private int RateCount() => (_rate44 ? 1 : 0) + (_rate48 ? 1 : 0);

    private void SetGuarded(ref bool field, bool value, bool wouldLeaveNone, [CallerMemberName] string? name = null)
    {
        if (wouldLeaveNone)
        {
            Raise(name); // bounce the checkbox back
            return;
        }
        Set(ref field, value, name);
    }

    /// <summary>Most commonly used AAC settings.</summary>
    public void ApplyPreset()
    {
        _allowMono = false; _allowStereo = true;
        _rate44 = _rate48 = true;
        _aacPreferredRate = 0;
        _aacBitrate = 0;
        _aacBitrateMode = 0;
        _aacPeakBitrate = 0;
        _aacBandwidth = 0;
        _aacAfterburner = true;
        _holdSeconds = 3;
        Raise(string.Empty); // refresh all bindings
    }
}

public sealed class BtAudioDevice : Observable
{
    private bool _connected;

    public required string Name { get; init; }
    public required ulong Address { get; init; }
    public string AddressText => FormatAddress(Address);

    public static string FormatAddress(ulong address) =>
        string.Join(":", BitConverter.GetBytes(address).Take(6).Reverse().Select(b => b.ToString("X2")));
    public bool Connected { get => _connected; set => Set(ref _connected, value); }
    public required DeviceSettings Settings { get; init; }
}

/// <summary>Live link state written by the encoder service to status\&lt;address&gt;.json.</summary>
public sealed class LinkStatus
{
    public string Codec { get; set; } = "";
    public string ChannelMode { get; set; } = "";
    public int SampleRate { get; set; }
    public int BitDepth { get; set; }
    public int BitrateKbps { get; set; }
    public int MeasuredBitrateKbps { get; set; }
    // Negotiated A2DP AAC codec configuration (empty/0 when the link is SBC).
    public string AacObjectType { get; set; } = "";
    public int AacSamplingFrequency { get; set; }
    public string AacChannels { get; set; } = "";
    public bool AacVbr { get; set; }
    public int AacBitrateKbps { get; set; }
    public bool Streaming { get; set; }
    public string Quality { get; set; } = "";
    public long DroppedPackets { get; set; }
    public string Avrcp { get; set; } = "unknown";
    public bool AbsoluteVolume { get; set; }
    public double VolumeDb { get; set; }
    public bool Muted { get; set; }
    [System.Text.Json.Serialization.JsonIgnore] public DateTime Written { get; set; }
}
