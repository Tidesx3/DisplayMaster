using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using DisplayMaster.Services;

namespace DisplayMaster.ViewModels;

public enum GuideStep { Choose, Usb, Wifi, Done }

/// <summary>
/// The guide that walks a new user through connecting the first device. Opens by itself on the
/// very first start, later from "Getting started" in the menu. It follows what the engine
/// reports: a device that connects takes it to the last step.
/// </summary>
public sealed partial class GuideViewModel : ObservableObject
{
    private const string SettingName = "ShowGuide";

    private readonly MainViewModel _main;
    private readonly bool _usedBefore = UsedBefore();

    [ObservableProperty] public partial bool IsOpen { get; set; }
    [ObservableProperty] public partial GuideStep Step { get; set; }
    /// <summary>What the guide is waiting for right now (USB and Wi-Fi steps).</summary>
    [ObservableProperty] public partial string StatusText { get; set; } = "";
    [ObservableProperty] public partial bool IsWaiting { get; set; } = true;
    [ObservableProperty] public partial string ConnectedText { get; set; } = "";

    public bool IsChoose => Step == GuideStep.Choose;
    public bool IsUsb => Step == GuideStep.Usb;
    public bool IsWifi => Step == GuideStep.Wifi;
    public bool IsDone => Step == GuideStep.Done;
    public bool IsConnecting => IsUsb || IsWifi;

    public GuideViewModel(MainViewModel main)
    {
        _main = main;
        main.DeviceConnected += device =>
        {
            if (IsOpen) Finish(device);
        };
        main.DevicesChanged += _ => Refresh();  // after every status poll
        main.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(MainViewModel.WifiEnabled)) Refresh();
        };
    }

    /// <summary>
    /// Files only a running engine creates, so this isn't someone's first start (the installer
    /// itself already writes a log). Must be checked before the app starts the engine.
    /// </summary>
    private static bool UsedBefore()
    {
        var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "DisplayMaster");
        return new[] { "identity.key", "host.ini", "trusted_devices.txt" }.Any(f => File.Exists(Path.Combine(dir, f)));
    }

    /// <summary>New users get the guide until they finish or skip it; people who update never do.</summary>
    public void OpenForNewUsers()
    {
        var show = SettingsViewModel.ReadAppSetting(SettingName, -1);
        if (show < 0) SettingsViewModel.WriteAppSetting(SettingName, show = _usedBefore ? 0 : 1);
        if (show == 1) Open();
    }

    public void Open()
    {
        Step = GuideStep.Choose;
        IsOpen = true;
    }

    [RelayCommand]
    public void Close()
    {
        IsOpen = false;
        SettingsViewModel.WriteAppSetting(SettingName, 0);
    }

    [RelayCommand] private void PickUsb() => Step = GuideStep.Usb;
    [RelayCommand] private void PickWifi() => Step = GuideStep.Wifi;
    [RelayCommand] private void Back() => Step = GuideStep.Choose;

    /// <summary>For a device that was connected before the guide was opened.</summary>
    [RelayCommand(CanExecute = nameof(CanContinue))]
    private void Continue()
    {
        if ((ConnectedHere ?? _main.Devices.FirstOrDefault()) is { } device) Finish(device);
    }

    private bool CanContinue() => _main.HasDevices;

    /// <summary>A device connected the way this step describes.</summary>
    private DeviceViewModel? ConnectedHere => _main.Devices.FirstOrDefault(d => d.IsUsb == IsUsb);

    private void Finish(DeviceViewModel device)
    {
        ConnectedText = Loc.F("Guide_Connected", device.Name);
        Step = GuideStep.Done;
    }

    partial void OnStepChanged(GuideStep value)
    {
        OnPropertyChanged(nameof(IsChoose));
        OnPropertyChanged(nameof(IsUsb));
        OnPropertyChanged(nameof(IsWifi));
        OnPropertyChanged(nameof(IsDone));
        OnPropertyChanged(nameof(IsConnecting));
        Refresh();
    }

    private void Refresh()
    {
        ContinueCommand.NotifyCanExecuteChanged();
        if (!IsConnecting) return;
        (StatusText, IsWaiting) = Status();
    }

    private (string Text, bool Waiting) Status()
    {
        if (!_main.HostReachable) return (Loc.S("Guide_Starting"), true);
        if (ConnectedHere is { } device) return (Loc.F("Guide_Connected", device.Name), false);
        if (IsWifi) return _main.WifiEnabled ? (Loc.S("Guide_Waiting"), true) : (Loc.S("Guide_WifiOff"), false);
        if (!_main.AdbAvailable) return (Loc.S("ConnectionPage_5/Message"), false);
        if (_main.UsbPromptPending) return (Loc.S("Guide_UsbAllow"), true);
        return (Loc.S(_main.UsbDeviceReady ? "Guide_UsbFound" : "Guide_Waiting"), true);
    }
}
