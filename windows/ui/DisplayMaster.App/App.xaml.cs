using CommunityToolkit.Mvvm.Input;
using DisplayMaster.ViewModels;
using H.NotifyIcon;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;

using DisplayMaster.Services;

namespace DisplayMaster;

public partial class App : Application
{
    private const string InstanceMutexName = "DisplayMaster.App.SingleInstance";
    private const string ShowEventName = "DisplayMaster.App.Show";

    private MainWindow? _window;
    private TaskbarIcon? _tray;
    private Mutex? _instanceMutex;
    private EventWaitHandle? _showEvent;
    private bool _quitting;
    private bool _trayHintShown;
    private readonly Dictionary<int, ContentDialog> _approvalDialogs = new();

    public static MainViewModel ViewModel { get; private set; } = null!;

    /// <summary>Opens a page of the main window, for links between pages.</summary>
    public static void ShowPage(string page) => ((App)Current)._window?.ShowPage(page);

    public App()
    {
        InitializeComponent();
        // A crash otherwise only shows up as a generic XAML error code in the event log.
        UnhandledException += (_, e) => LogCrash(e.Exception);
        AppDomain.CurrentDomain.UnhandledException += (_, e) => LogCrash(e.ExceptionObject as Exception);
    }

    private static void LogCrash(Exception? e) => AppLog.Crash(e);

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        // --lang=de-DE: show the app in another language than Windows' (testing translations).
        var lang = Environment.GetCommandLineArgs().FirstOrDefault(a => a.StartsWith("--lang="))?["--lang=".Length..];
        if (!string.IsNullOrEmpty(lang)) Microsoft.Windows.Globalization.ApplicationLanguages.PrimaryLanguageOverride = lang;
        // Support: when the window won't open, `DisplayMaster.exe --export-logs` still puts the
        // report on the desktop.
        if (Environment.GetCommandLineArgs().Contains("--export-logs"))
        {
            Services.LogExport.CreateAsync().GetAwaiter().GetResult();
            Environment.Exit(0);
        }
        if (Environment.GetCommandLineArgs().Contains("--smoke-test"))
        {
            SmokeTest();
            return;
        }
        // Second launch: ask the running instance to show itself, then exit.
        _instanceMutex = new Mutex(true, InstanceMutexName, out var first);
        _showEvent = new EventWaitHandle(false, EventResetMode.AutoReset, ShowEventName);
        if (!first)
        {
            _showEvent.Set();
            Exit();
            return;
        }
        var dispatcher = DispatcherQueue.GetForCurrentThread();
        ThreadPool.RegisterWaitForSingleObject(_showEvent, (_, _) => dispatcher.TryEnqueue(ShowWindow), null, -1, false);

        ViewModel = new MainViewModel(dispatcher);
        _window = new MainWindow();
        _window.AppWindow.Closing += (_, e) =>
        {
            if (_quitting) return;
            // Closing the window keeps DisplayMaster running in the tray.
            e.Cancel = true;
            HideToTray();
        };
        // Minimizing does the same: the window leaves the taskbar and lives in the tray.
        _window.AppWindow.Changed += (sender, e) =>
        {
            if (e.DidPresenterChange || sender.Presenter is not OverlappedPresenter p) return;
            if (p.State == OverlappedPresenterState.Minimized && sender.IsVisible) HideToTray();
        };
        ViewModel.Guide.OpenForNewUsers();
        CreateTrayIcon();
        // The installer replaces this app and the engine, then starts the app again.
        ViewModel.Update.InstallerStarted += () => _ = QuitAsync();
        ViewModel.ApprovalRequested += device => _ = AskApprovalAsync(device);
        ViewModel.ApprovalResolved += id =>
        {
            if (_approvalDialogs.Remove(id, out var dialog)) dialog.Hide();
        };
        ViewModel.DeviceConnected += device => Notify(Loc.F("Notify_Connected", device.Name), $"{device.TransportText} · {device.ModeText}");
        ViewModel.DeviceDisconnected += name => Notify(Loc.F("Notify_Disconnected", name), Loc.S("Notify_DisconnectedText"));
        // Not a connect/disconnect message: shown even with those switched off.
        ViewModel.VideoProblem.Raised += (title, text) => Notify(title, text, always: true);
        ViewModel.InstallProblem.Raised += (title, text) => Notify(title, text, always: true);
        ViewModel.OutdatedAppFound += (title, text) => Notify(title, text);
        ViewModel.DevicesChanged += count =>
        {
            RebuildTrayMenu();
            if (!TryShowTrayIcon()) return;  // also retries a tray icon that failed to appear
            try
            {
                _tray!.ToolTipText = count == 0 ? "DisplayMaster" : Loc.F(count == 1 ? "Tray_OneDevice" : "Tray_Devices", count);
            }
            catch (Exception e)
            {
                AppLog.Handled("Tray tooltip", e);
            }
        };

        // Started at logon with --tray: stay in the notification area.
        if (!Environment.GetCommandLineArgs().Contains("--tray")) _window.Activate();
    }

    /// <summary>
    /// tools\package.ps1 runs the published app with --smoke-test before releasing: builds the
    /// view models and every page without showing a window, starting the engine or taking the
    /// single-instance lock, then exits 0. A startup crash fails the release instead of users.
    /// </summary>
    private void SmokeTest()
    {
        Services.HostClient.LaunchEngine = false;
        // Texts must resolve (x:Uid and Loc share the app's .pri); a missing one shows its key.
        if (Loc.S("Tray_Quit") == "Tray_Quit") Environment.Exit(3);
        // Updates depend on this order, and a test build must never miss the release after it.
        var order = new[] { "0.7.1", "0.7.2-test1", "0.7.2-test2", "0.7.2-test10+abc", "v0.7.2", "0.7.10", "0.8.0-test1", "0.8.0" }
            .Select(Services.ProductVersion.Parse).ToArray();
        if (order.Zip(order.Skip(1)).Any(p => p.First is null || p.First.CompareTo(p.Second) >= 0)) Environment.Exit(4);
        var dispatcher = DispatcherQueue.GetForCurrentThread();
        ViewModel = new MainViewModel(dispatcher);
        _window = new MainWindow();
        RebuildTrayMenu();  // the menu, without creating the tray icon itself
        dispatcher.TryEnqueue(async () =>
        {
            foreach (var page in new[] { "devices", "pen", "connection", "settings" })
            {
                _window.ShowPage(page);
                await Task.Delay(300);
            }
            ViewModel.Guide.Open();
            foreach (var step in Enum.GetValues<GuideStep>())
            {
                ViewModel.Guide.Step = step;
                await Task.Delay(100);
            }
            Environment.Exit(0);
        });
    }

    private void Notify(string title, string message, bool always = false)
    {
        if (!TrayReady || (!always && !ViewModel.Settings.NotifyDevices)) return;
        try
        {
            _tray!.ShowNotification(title, message);
        }
        catch (Exception e)
        {
            AppLog.Handled("Notification", e);
        }
    }

    private readonly MenuFlyout _menu = new();
    private string _menuDevices = "?";

    /// <summary>Tray menu: one Disconnect entry per device, then Open / Settings / Quit.</summary>
    private void RebuildTrayMenu()
    {
        var devices = ViewModel.Devices.ToList();
        var signature = string.Join("|", devices.Select(d => $"{d.Id}:{d.Name}"));
        if (signature == _menuDevices) return;  // polled every second; only rebuild on changes
        _menuDevices = signature;

        _menu.Items.Clear();
        if (devices.Count == 0)
            _menu.Items.Add(new MenuFlyoutItem { Text = Loc.S("Tray_NoDevices"), IsEnabled = false });
        foreach (var device in devices)
            _menu.Items.Add(new MenuFlyoutItem
            {
                Text = Loc.F("Tray_Disconnect", device.Name),
                Icon = new FontIcon { Glyph = "\uE8CD" },
                Command = new RelayCommand(() => ViewModel.DisconnectCommand.Execute(device)),
            });
        _menu.Items.Add(new MenuFlyoutSeparator());
        _menu.Items.Add(new MenuFlyoutItem { Text = Loc.S("Tray_Open"), Icon = new FontIcon { Glyph = "\uE7F4" }, Command = new RelayCommand(ShowWindow) });
        _menu.Items.Add(new MenuFlyoutItem
        {
            Text = Loc.S("Tray_Settings"),
            Icon = new FontIcon { Glyph = "\uE713" },
            Command = new RelayCommand(() =>
            {
                ShowWindow();
                _window?.ShowPage("settings");
            }),
        });
        _menu.Items.Add(new MenuFlyoutSeparator());
        _menu.Items.Add(new MenuFlyoutItem { Text = Loc.S("Tray_Quit"), Icon = new FontIcon { Glyph = "\uE7E8" }, Command = new AsyncRelayCommand(QuitAsync) });
    }

    private void CreateTrayIcon()
    {
        RebuildTrayMenu();
        var menu = _menu;

        _tray = new TaskbarIcon
        {
            ToolTipText = "DisplayMaster",
            IconSource = new BitmapImage(new Uri(Path.Combine(AppContext.BaseDirectory, "Assets", "TrayIcon.ico"))),
            ContextFlyout = menu,
            ContextMenuMode = ContextMenuMode.PopupMenu,
            NoLeftClickDelay = true,
            LeftClickCommand = new RelayCommand(ShowWindow),
        };
        TryShowTrayIcon();
    }

    private bool TrayReady => _tray is { IsCreated: true };
    private DateTime _lastTrayAttempt = DateTime.MinValue;

    /// <summary>
    /// Puts the icon in the notification area. That can fail (Windows refuses it, e.g. while
    /// Explorer is still starting): the app then runs without it and tries again every 10 s.
    /// </summary>
    private bool TryShowTrayIcon()
    {
        if (_tray is null) return false;
        if (_tray.IsCreated) return true;
        if (DateTime.UtcNow - _lastTrayAttempt < TimeSpan.FromSeconds(10)) return false;
        _lastTrayAttempt = DateTime.UtcNow;
        try
        {
            _tray.ForceCreate(enablesEfficiencyMode: false);
        }
        catch (Exception e)
        {
            AppLog.Handled("Tray icon", e);
        }
        return _tray.IsCreated;
    }

    /// <summary>"Allow this device?" for unknown Wi-Fi devices (they could otherwise control the PC).</summary>
    private async Task AskApprovalAsync(Services.PendingDevice device)
    {
        ShowWindow();
        if (_window?.Content?.XamlRoot is not { } root) return;
        var remember = new CheckBox { Content = Loc.S("Approve_Remember"), IsChecked = true };
        var body = new StackPanel { Spacing = 12 };
        body.Children.Add(new TextBlock
        {
            Text = Loc.F("Approve_Text", device.Name, device.Model, device.Address),
            TextWrapping = TextWrapping.Wrap,
        });
        if (!string.IsNullOrEmpty(device.Code))
        {
            // Same code on both screens = nobody on the network is sitting in between.
            body.Children.Add(new TextBlock
            {
                Text = Loc.S("Approve_Code"),
                TextWrapping = TextWrapping.Wrap,
            });
            body.Children.Add(new TextBlock
            {
                Text = device.Code,
                FontSize = 34,
                FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
                FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Cascadia Mono, Consolas"),
                CharacterSpacing = 120,
                HorizontalAlignment = HorizontalAlignment.Center,
                IsTextSelectionEnabled = false,
            });
        }
        body.Children.Add(remember);
        var dialog = new ContentDialog
        {
            XamlRoot = root,
            Title = Loc.S("Approve_Title"),
            Content = body,
            PrimaryButtonText = Loc.S("Approve_Allow"),
            CloseButtonText = Loc.S("Approve_Deny"),
            DefaultButton = ContentDialogButton.Close,
        };
        _approvalDialogs[device.Id] = dialog;
        var result = await dialog.ShowAsync();
        // Hidden because the request vanished: nothing to answer.
        if (!_approvalDialogs.Remove(device.Id)) return;
        await ViewModel.AnswerApprovalAsync(device.Id, result == ContentDialogResult.Primary, remember.IsChecked == true);
    }

    private void HideToTray()
    {
        if (_window is null) return;
        if (!TryShowTrayIcon())
        {
            // No tray icon: hiding would leave no way back to the window. Stay on the taskbar.
            if (_window.AppWindow.Presenter is OverlappedPresenter { State: not OverlappedPresenterState.Minimized } p)
                p.Minimize();
            return;
        }
        _window.AppWindow.Hide();
        if (_trayHintShown) return;
        // Once per run, so it doesn't look like the app quit (Quit is in the tray menu).
        _trayHintShown = true;
        Notify(Loc.S("Tray_StillRunning"), Loc.S("Tray_StillRunningText"), always: true);
    }

    private void ShowWindow()
    {
        if (_window is null) return;
        _window.AppWindow.Show();
        if (_window.AppWindow.Presenter is OverlappedPresenter { State: OverlappedPresenterState.Minimized } p) p.Restore();
        _window.Activate();
    }

    private async Task QuitAsync()
    {
        _quitting = true;
        // The engine stops with the app, like closing any other display tool.
        await ViewModel.ShutdownHostAsync();
        ViewModel.Dispose();
        _tray?.Dispose();
        _window?.Close();
        _instanceMutex?.ReleaseMutex();
        Exit();
    }
}
