using DisplayMaster.ViewModels;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;

namespace DisplayMaster.Views;

/// <summary>
/// The first-start guide, shown in place of the menu and the pages. Deliberately not a dialog:
/// "Allow this device?" is one, and only one can be open at a time.
/// </summary>
public sealed partial class GuideView : UserControl
{
    public MainViewModel Main => App.ViewModel;
    public GuideViewModel Guide => App.ViewModel.Guide;

    public GuideView()
    {
        InitializeComponent();
        Guide.PropertyChanged += (_, e) =>
        {
            if (!Guide.IsOpen) return;
            if (e.PropertyName is nameof(GuideViewModel.Step) or nameof(GuideViewModel.IsOpen))
                DispatcherQueue.TryEnqueue(StartStep);  // once the new step is laid out
            else if (e.PropertyName == nameof(GuideViewModel.StatusText))
                FrameworkElementAutomationPeer.FromElement(StatusLine)?.RaiseAutomationEvent(AutomationEvents.LiveRegionChanged);
        };
    }

    /// <summary>The button that had the focus is gone with the previous step.</summary>
    private void StartStep()
    {
        Scroller.ChangeView(null, 0, null, disableAnimation: true);
        (FocusManager.FindFirstFocusableElement(Root) as Control)?.Focus(FocusState.Programmatic);
    }
}
