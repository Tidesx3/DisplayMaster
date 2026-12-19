using System.Diagnostics;

namespace DisplayMaster.Services;

/// <summary>
/// "Report on GitHub": saves the log file on the desktop, shows it, and opens the bug report form
/// with everything the app knows filled in. The user attaches the file and submits it.
/// </summary>
public static class ProblemReport
{
    private const int MaxProblemLength = 500;  // the whole address has to stay short enough for the browser

    /// <summary>Returns what to do next, for the user.</summary>
    /// <param name="problem">In English, without device names or addresses: issues are public. Empty: the user describes it.</param>
    public static async Task<string> OpenAsync(string problem)
    {
        string result;
        try
        {
            var path = await LogExport.CreateAsync();
            result = Loc.F("Report_Done", Path.GetFileName(path));
            Process.Start("explorer.exe", $"/select,\"{path}\"");
        }
        catch (Exception e)
        {
            AppLog.Handled("Log export", e);
            result = Loc.F("Export_Failed", e.Message);  // the report is still worth sending
        }
        try
        {
            Process.Start(new ProcessStartInfo(Url(problem, LogExport.GraphicsCards())) { UseShellExecute = true });
        }
        catch (Exception e)
        {
            AppLog.Handled("Report page", e);
            result = Loc.F("Report_NoBrowser", $"github.com/{UpdateService.Repository}/issues");
        }
        return result;
    }

    /// <summary>The keys are the field ids in .github/ISSUE_TEMPLATE/bug_report.yml.</summary>
    internal static string Url(string problem, string graphicsCards)
    {
        if (problem.Length > MaxProblemLength) problem = problem[..MaxProblemLength];
        var fields = new List<(string Key, string Value)>
        {
            ("template", "bug_report.yml"),
            ("version", UpdateService.CurrentVersion.ToString(3)),
            ("gpu", graphicsCards),
        };
        if (problem.Length > 0)
        {
            fields.Add(("title", problem.Split('\n')[0]));
            fields.Add(("what-happened", $"The PC app showed this error:\n> {problem.Replace("\n", "\n> ")}\n\nWhat I was doing:\n"));
        }
        return $"https://github.com/{UpdateService.Repository}/issues/new?" +
               string.Join("&", fields.Select(f => $"{f.Key}={Uri.EscapeDataString(f.Value)}"));
    }
}
