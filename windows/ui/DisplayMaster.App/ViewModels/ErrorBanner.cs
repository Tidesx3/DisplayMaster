using CommunityToolkit.Mvvm.ComponentModel;
using DisplayMaster.Services;

namespace DisplayMaster.ViewModels;

/// <summary>
/// An error the engine reports in its status, shown as a banner on the Devices page. Closing it
/// hides that error; a new one (another id) shows again. UI thread only.
/// </summary>
public sealed partial class ErrorBanner : ObservableObject
{
    [ObservableProperty] public partial string Title { get; set; } = "";
    [ObservableProperty] public partial string Text { get; set; } = "";
    [ObservableProperty] public partial string Tips { get; set; } = "";
    [ObservableProperty] public partial string Details { get; set; } = "";
    /// <summary>The problem in English, for a bug report (public: no device name).</summary>
    [ObservableProperty] public partial string Report { get; set; } = "";
    [ObservableProperty] public partial bool IsOpen { get; set; }

    /// <summary>A new error (title, text), for a notification.</summary>
    public event Action<string, string>? Raised;

    private int _id, _dismissedId;
    private bool _syncing;

    public void Show(int id, string title, string text, string tips, string detail, string report)
    {
        Title = title;
        Text = text;
        Tips = tips;
        Details = Loc.F("VideoError_Details", detail);
        Report = report;
        SetOpen(id != _dismissedId);
        if (id == _id) return;
        _id = id;
        Raised?.Invoke(title, text);
    }

    /// <param name="solved">False: the engine can't be reached, so nobody knows.</param>
    public void Hide(bool solved)
    {
        SetOpen(false);
        if (solved) _id = _dismissedId = 0;  // a restarted engine counts from 1 again
    }

    private void SetOpen(bool open)
    {
        _syncing = true;
        IsOpen = open;
        _syncing = false;
    }

    partial void OnIsOpenChanged(bool value)
    {
        if (!value && !_syncing) _dismissedId = _id;  // the user closed it
    }
}
