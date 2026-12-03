namespace DisplayMaster.Services;

/// <summary>
/// %LOCALAPPDATA%\DisplayMaster\app-crash.log: crashes, and errors the app survived (so a bug
/// report's exported log shows them). Never throws.
/// </summary>
public static class AppLog
{
    public static string FilePath { get; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "DisplayMaster", "app-crash.log");

    private static readonly HashSet<string> Reported = new();

    public static void Crash(Exception? e) => Append("", e);

    /// <summary>An error the app handled and kept running after. Each distinct one is written once per run.</summary>
    public static void Handled(string where, Exception e)
    {
        lock (Reported)
        {
            if (!Reported.Add($"{where}|{e.GetType().FullName}|{e.Message}")) return;
        }
        Append($"(handled, the app kept running) {where}: ", e);
    }

    private static void Append(string prefix, Exception? e)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath)!);
            lock (Reported)
            {
                File.AppendAllText(FilePath,
                    $"{DateTime.Now:yyyy-MM-dd HH:mm:ss} DisplayMaster {UpdateService.CurrentVersion}{Environment.NewLine}{prefix}{e}{Environment.NewLine}{Environment.NewLine}");
            }
        }
        catch
        {
            // Nothing sensible left to do.
        }
    }
}
