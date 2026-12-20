using DisplayMaster.ViewModels;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;

namespace DisplayMaster.Views;

public sealed partial class DevicesPage : Page
{
    public MainViewModel ViewModel => App.ViewModel;

    public DevicesPage()
    {
        InitializeComponent();
    }

    /// <summary>
    /// Every visit creates a new page. A list left attached to the shared collection throws on the
    /// next device, and the page on screen then never hears about it.
    /// </summary>
    protected override void OnNavigatedFrom(NavigationEventArgs e)
    {
        base.OnNavigatedFrom(e);
        DeviceList.ItemsSource = null;
    }

    private void ShowQrCode_Click(object sender, RoutedEventArgs e) => App.ShowPage("connection");

    private void Disconnect_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is DeviceViewModel device)
            ViewModel.DisconnectCommand.Execute(device);
    }
}
