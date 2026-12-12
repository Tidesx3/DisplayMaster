using DisplayMaster.ViewModels;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;

namespace DisplayMaster.Views;

public sealed partial class ConnectionPage : Page
{
    public MainViewModel ViewModel => App.ViewModel;

    public ConnectionPage()
    {
        InitializeComponent();
    }

    /// <summary>
    /// Every visit creates a new page. A list left attached to the shared collection throws on the
    /// next trusted device, and the page on screen then never hears about it.
    /// </summary>
    protected override void OnNavigatedFrom(NavigationEventArgs e)
    {
        base.OnNavigatedFrom(e);
        TrustedList.ItemsSource = null;
    }

    public static string YesNo(bool value, string yes, string no) => value ? yes : no;

    private void Forget_Click(object sender, Microsoft.UI.Xaml.RoutedEventArgs e)
    {
        if ((sender as Microsoft.UI.Xaml.FrameworkElement)?.Tag is Services.TrustedDevice device)
            ViewModel.ForgetDeviceCommand.Execute(device);
    }
}
