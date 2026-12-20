using System.Diagnostics;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace DisplayMaster.Services;

// Mirrors Host::status_json() in windows/host/src/session/host.cpp.
public sealed record StatusResponse(
    bool Ok, string? Version, HostInfo? Host, List<SessionInfo>? Sessions,
    List<PendingDevice>? Pending, List<TrustedDevice>? Trusted, VideoError? VideoError = null,
    AppInstallError? AppInstallError = null);

/// <summary>
/// Video couldn't start on a device because the PC has no usable encoder (cleared once a device
/// streams). <c>Code</c>: "driver_too_old" or "no_encoder"; <c>Detail</c>: English, technical.
/// A new error gets a new <c>Id</c>.
/// </summary>
public sealed record VideoError(int Id, string Device, string Gpu, string Code, string Detail);

/// <summary>
/// The Android app couldn't be installed or updated over USB (cleared once it worked on that device).
/// <c>Code</c>: "blocked", "no_answer", "other_key", "storage", "old_android" or "failed".
/// </summary>
public sealed record AppInstallError(int Id, string Device, string Code, string Detail);

/// <summary>A Wi-Fi device waiting for the user to allow it. <c>Code</c>: pairing code, also shown on the device.</summary>
public sealed record PendingDevice(int Id, string Name, string Model, string Address, string? Code = null);

public sealed record TrustedDevice(string DeviceId, string Name);

public sealed record HostInfo(
    string Name, int Port, bool Wifi, bool Elevated, bool Vdd, bool Adb,
    List<string> Addresses, List<string> AdbReady, List<string> AdbUnauthorized, PenCurve? Pen,
    string? ApkPath = null, StreamSettings? Stream = null,
    bool WindowHotkey = true, bool WindowHotkeyActive = false, bool AdbAutoInstall = true);

/// <summary>Picture settings. BitrateKbps 0 = automatic; Locked = set by engine command-line flags.</summary>
public sealed record StreamSettings(string Codec, int BitrateKbps, int MaxFps, double Scale, bool Locked);

public sealed record PenCurve(double Min, double Max, double Gamma);

public sealed record MonitorRect(int X, int Y, int W, int H);

public sealed record SessionInfo(
    int Id, string Name, string Model, string Transport, bool Streaming, string Mode, string Codec,
    int Width, int Height, int Fps, int BitrateKbps, string Encoder, string Gpu, string Monitor, bool Pen,
    double SentFps, double Mbps, double EncodeMs, double DecodeMs, int Dropped, MonitorRect Rect,
    bool Udp = false, int UdpLostFrames = 0, string Position = "right",
    string AppVersion = "", bool AppOutdated = false);

/// <summary>
/// Talks to DisplayMasterHost.exe over \\.\pipe\DisplayMaster.Control (one JSON request,
/// one JSON response). Reconnects transparently; starts the host if it isn't running.
/// </summary>
public sealed class HostClient : IDisposable
{
    private const string PipeName = "DisplayMaster.Control";
    private static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
        PropertyNameCaseInsensitive = true,
        NumberHandling = JsonNumberHandling.AllowReadingFromString,
    };

    private readonly SemaphoreSlim _lock = new(1, 1);
    // Cancelled by Dispose: requests still running end quietly instead of touching a disposed client.
    private readonly CancellationTokenSource _disposed = new();
    private NamedPipeClientStream? _pipe;
    private DateTime _lastLaunchAttempt = DateTime.MinValue;

    public async Task<StatusResponse?> GetStatusAsync(CancellationToken ct = default)
    {
        var reply = await RequestAsync("{\"cmd\":\"status\"}", ct);
        return reply is null ? null : JsonSerializer.Deserialize<StatusResponse>(reply, Json);
    }

    public Task DisconnectAsync(int sessionId) => RequestAsync($"{{\"cmd\":\"disconnect\",\"id\":{sessionId}}}");

    /// <summary>Ctrl+Alt+Win+Right sends the active window to the devices in turn.</summary>
    public Task<bool> SetWindowHotkeyAsync(bool enabled) =>
        SendAsync($"{{\"cmd\":\"set_window_hotkey\",\"enabled\":{(enabled ? "true" : "false")}}}");

    /// <summary>Whether a USB device gets the bundled DisplayMaster app installed on connect.</summary>
    public Task<bool> SetAdbAutoInstallAsync(bool enabled) =>
        SendAsync($"{{\"cmd\":\"set_adb_auto_install\",\"enabled\":{(enabled ? "true" : "false")}}}");

    public Task<bool> SetWifiAsync(bool enabled) =>
        SendAsync($"{{\"cmd\":\"set_wifi\",\"enabled\":{(enabled ? "true" : "false")}}}");

    public Task ShutdownHostAsync()
    {
        // Asked to exit (quitting, or restarting elevated): a status poll in the meantime must
        // not start it again.
        _lastLaunchAttempt = DateTime.UtcNow;
        return RequestAsync("{\"cmd\":\"shutdown\"}");
    }

    public Task ApproveAsync(int id, bool allow, bool remember) =>
        RequestAsync($"{{\"cmd\":\"approve\",\"id\":{id},\"allow\":{Bool(allow)},\"remember\":{Bool(remember)}}}");

    public Task ForgetDeviceAsync(string deviceId) =>
        RequestAsync($"{{\"cmd\":\"forget_device\",\"device_id\":{JsonSerializer.Serialize(deviceId)}}}");

    private static string Bool(bool b) => b ? "true" : "false";

    /// <summary>Where the device's extended screen sits: right, left, above, below (saved per device).</summary>
    public Task SetPositionAsync(int sessionId, string position) =>
        RequestAsync($"{{\"cmd\":\"set_position\",\"id\":{sessionId},\"position\":\"{position}\"}}");

    public Task<bool> SetStreamAsync(int bitrateKbps, int maxFps, double scale, string codec) =>
        SendAsync(FormattableString.Invariant(
            $"{{\"cmd\":\"set_stream\",\"bitrate_kbps\":{bitrateKbps},\"max_fps\":{maxFps},\"scale\":{scale:0.###},\"codec\":\"{codec}\"}}"));

    public Task<bool> SetPenAsync(double min, double max, double gamma) =>
        SendAsync(string.Create(System.Globalization.CultureInfo.InvariantCulture,
            $"{{\"cmd\":\"set_pen\",\"min\":{min:0.###},\"max\":{max:0.###},\"gamma\":{gamma:0.###}}}"));

    /// <summary>False if the engine didn't get the request (not running, still starting).</summary>
    private async Task<bool> SendAsync(string request) => await RequestAsync(request) is not null;

    private async Task<string?> RequestAsync(string request, CancellationToken cancel = default)
    {
        if (_disposed.IsCancellationRequested) return null;
        using var linked = CancellationTokenSource.CreateLinkedTokenSource(cancel, _disposed.Token);
        var ct = linked.Token;
        try
        {
            await _lock.WaitAsync(ct);
        }
        catch (OperationCanceledException)
        {
            return null;
        }
        try
        {
            for (var attempt = 0; attempt < 2; attempt++)
            {
                try
                {
                    var pipe = await EnsureConnectedAsync(ct);
                    if (pipe is null) return null;
                    var bytes = Encoding.UTF8.GetBytes(request);
                    await pipe.WriteAsync(bytes, ct);
                    return await ReadMessageAsync(pipe, ct);
                }
                catch (IOException)
                {
                    DropConnection();  // host restarted: reconnect once
                }
            }
            return null;
        }
        catch (OperationCanceledException)
        {
            return null;
        }
        catch (ObjectDisposedException)
        {
            return null;  // Dispose closed the pipe under this request
        }
        finally
        {
            _lock.Release();
        }
    }

    private static async Task<string> ReadMessageAsync(NamedPipeClientStream pipe, CancellationToken ct)
    {
        var buffer = new byte[64 * 1024];
        using var ms = new MemoryStream();
        do
        {
            var n = await pipe.ReadAsync(buffer, ct);
            if (n == 0) throw new IOException("pipe closed");
            ms.Write(buffer, 0, n);
        } while (!pipe.IsMessageComplete);
        return Encoding.UTF8.GetString(ms.ToArray());
    }

    private async Task<NamedPipeClientStream?> EnsureConnectedAsync(CancellationToken ct)
    {
        if (_pipe is { IsConnected: true }) return _pipe;
        DropConnection();
        var pipe = new NamedPipeClientStream(".", PipeName, PipeDirection.InOut, PipeOptions.Asynchronous);
        try
        {
            await pipe.ConnectAsync(300, ct);
            pipe.ReadMode = PipeTransmissionMode.Message;
            _pipe = pipe;
            return pipe;
        }
        catch (TimeoutException)
        {
            pipe.Dispose();
            TryLaunchHost();
            return null;
        }
    }

    private void DropConnection()
    {
        _pipe?.Dispose();
        _pipe = null;
    }

    /// <summary>Starts the host engine if nobody else did (installed builds use the elevated engine task).</summary>
    /// <summary>False in the app's --smoke-test: never start the engine.</summary>
    public static bool LaunchEngine { get; set; } = true;

    private void TryLaunchHost()
    {
        if (!LaunchEngine || _disposed.IsCancellationRequested) return;
        if (DateTime.UtcNow - _lastLaunchAttempt < TimeSpan.FromSeconds(10)) return;
        _lastLaunchAttempt = DateTime.UtcNow;
        if (Process.GetProcessesByName("DisplayMasterHost").Length > 0) return;
        if (HostExecutable.RunTask()) return;  // installed: elevated, no UAC prompt
        var exe = HostExecutable.Find();
        if (exe is null)
        {
            AppLog.Handled("Engine launch", new FileNotFoundException("DisplayMasterHost.exe is missing"));
            return;
        }
        try
        {
            Process.Start(new ProcessStartInfo(exe)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                WorkingDirectory = Path.GetDirectoryName(exe)!,
            });
        }
        catch (Exception e)
        {
            AppLog.Handled("Engine launch", e);
        }
    }

    public void Dispose()
    {
        if (_disposed.IsCancellationRequested) return;
        _disposed.Cancel();
        DropConnection();
        // _lock stays: a request still unwinding releases it (disposing it under that request
        // crashed the app on quit with ObjectDisposedException). It holds no handle to leak.
    }
}

public static class HostExecutable
{
    /// <summary>Next to the app when installed; the CMake output folder during development.</summary>
    public static string? Find()
    {
        var candidates = new List<string> { Path.Combine(AppContext.BaseDirectory, "DisplayMasterHost.exe") };
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (var i = 0; i < 12 && dir is not null; i++, dir = dir.Parent)
        {
            foreach (var config in new[] { "Release", "Debug" })
                candidates.Add(Path.Combine(dir.FullName, "build", "windows-x64", "windows", "host", config, "DisplayMasterHost.exe"));
        }
        return candidates.FirstOrDefault(File.Exists);
    }

    /// <summary>On-demand task created by the installer: runs the engine elevated, without a UAC prompt.</summary>
    public const string TaskName = @"\DisplayMaster\Engine";

    /// <summary>Starts the engine through the installed task. False if there is no task.</summary>
    public static bool RunTask()
    {
        try
        {
            using var p = Process.Start(new ProcessStartInfo("schtasks.exe", $"/Run /TN \"{TaskName}\"")
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            });
            p!.WaitForExit(5000);
            return p.ExitCode == 0;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>Start the engine elevated (task if installed, otherwise a UAC prompt).</summary>
    public static bool LaunchElevated()
    {
        if (RunTask()) return true;
        var exe = Find();
        if (exe is null) return false;
        try
        {
            Process.Start(new ProcessStartInfo(exe)
            {
                UseShellExecute = true,
                Verb = "runas",
                WindowStyle = ProcessWindowStyle.Hidden,
                WorkingDirectory = Path.GetDirectoryName(exe)!,
            });
            return true;
        }
        catch (System.ComponentModel.Win32Exception)
        {
            return false;  // user declined the UAC prompt
        }
    }
}
