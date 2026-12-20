using DisplayMaster.Services;
using DisplayMaster.Views;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Animation;
using Windows.Graphics;

namespace DisplayMaster;

public sealed partial class MainWindow : Window
{
    public ViewModels.UpdateViewModel Update => App.ViewModel.Update;
    private static ViewModels.GuideViewModel Guide => App.ViewModel.Guide;
    private object? _lastItem;  // selected before "Getting started"

    public MainWindow()
    {
        InitializeComponent();
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "AppIcon.ico"));
        AppWindow.TitleBar.PreferredHeightOption = TitleBarHeightOption.Tall;

        // Comfortable default size (in effective pixels), centered on the current display.
        var scale = GetDpiForWindow(WinRT.Interop.WindowNative.GetWindowHandle(this)) / 96.0;
        var size = new SizeInt32((int)(1040 * scale), (int)(700 * scale));
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        AppWindow.MoveAndResize(new RectInt32(area.X + (area.Width - size.Width) / 2,
                                              area.Y + (area.Height - size.Height) / 2, size.Width, size.Height));
        if (AppWindow.Presenter is OverlappedPresenter p)
        {
            p.PreferredMinimumWidth = Math.Min((int)(720 * scale), area.Width);
            p.PreferredMinimumHeight = Math.Min((int)(520 * scale), area.Height);
        }

        Nav.Loaded += (_, _) =>
        {
            // Windows' own word for "Settings" differs from the page's in some languages (Russian).
            if (Nav.SettingsItem is NavigationViewItem settings) settings.Content = Loc.S("SettingsPage_1/Text");
            if (ContentFrame.Content is SettingsPage) Nav.SelectedItem = Nav.SettingsItem;
        };
        Guide.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(Guide.IsOpen)) ShowGuide(Guide.IsOpen);
        };
        // --page=connection opens a specific page (tray menu entries, UI screenshots).
        ShowPage(Environment.GetCommandLineArgs().FirstOrDefault(a => a.StartsWith("--page="))?["--page=".Length..]);
    }

    public void ShowPage(string? page)
    {
        if (Guide.IsOpen)
        {
            // Settings from the tray menu: leave the guide, and lay out the menu for its items.
            Guide.Close();
            Nav.UpdateLayout();
        }
        if (page == "settings")
        {
            // SettingsItem exists only once the pane is laid out: until then, open the page
            // directly and select the item later (Nav.Loaded).
            if (Nav.SettingsItem is { } item) Nav.SelectedItem = item;
            else ContentFrame.Navigate(typeof(SettingsPage));
        }
        else
            Nav.SelectedItem = Nav.MenuItems.OfType<NavigationViewItem>().FirstOrDefault(i => (string)i.Tag == page) ??
                               Nav.MenuItems[0];
    }

    private async void ReleaseNotes_Click(object sender, RoutedEventArgs e) =>
        await Windows.System.Launcher.LaunchUriAsync(new Uri(Update.NotesUrl));

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(IntPtr hwnd);

    /// <summary>The guide takes the place of the menu and the pages.</summary>
    private void ShowGuide(bool show)
    {
        Nav.Visibility = Bind.CollapsedIf(show);
        GuideLayer.Visibility = Bind.VisibleIf(show);
        if (!show && Nav.SelectedItem == (object)GuideItem) Nav.SelectedItem = _lastItem ?? Nav.MenuItems[0];
    }

    private void Nav_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        if (args.SelectedItem == (object)GuideItem)
        {
            Guide.Open();
            return;
        }
        _lastItem = args.SelectedItem;
        var page = args.IsSettingsSelected
            ? typeof(SettingsPage)
            : (args.SelectedItem as NavigationViewItem)?.Tag switch
            {
                "connection" => typeof(ConnectionPage),
                "pen" => typeof(PenPage),
                _ => typeof(DevicesPage),
            };
        if (ContentFrame.CurrentSourcePageType != page)
            ContentFrame.Navigate(page, null, new EntranceNavigationTransitionInfo());
    }
}
