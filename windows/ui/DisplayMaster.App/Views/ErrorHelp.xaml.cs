using DisplayMaster.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace DisplayMaster.Views;

public sealed partial class ErrorHelp : UserControl
{
    public static readonly DependencyProperty TipsProperty =
        DependencyProperty.Register(nameof(Tips), typeof(string), typeof(ErrorHelp), new PropertyMetadata(""));
    public static readonly DependencyProperty DetailsProperty =
        DependencyProperty.Register(nameof(Details), typeof(string), typeof(ErrorHelp), new PropertyMetadata(""));
    public static readonly DependencyProperty ProblemProperty =
        DependencyProperty.Register(nameof(Problem), typeof(string), typeof(ErrorHelp), new PropertyMetadata(""));

    /// <summary>Numbered steps, one per line.</summary>
    public string Tips { get => (string)GetValue(TipsProperty); set => SetValue(TipsProperty, value); }

    /// <summary>The technical side, small. May be empty.</summary>
    public string Details { get => (string)GetValue(DetailsProperty); set => SetValue(DetailsProperty, value); }

    /// <summary>The error in English for the report, without device names or addresses.</summary>
    public string Problem { get => (string)GetValue(ProblemProperty); set => SetValue(ProblemProperty, value); }

    public ErrorHelp()
    {
        InitializeComponent();
    }

    private async void Report_Click(object sender, RoutedEventArgs e)
    {
        ReportButton.IsEnabled = false;
        ResultText.Text = Loc.S("Report_Working");
        ResultText.Visibility = Visibility.Visible;
        ResultText.Text = await ProblemReport.OpenAsync(Problem);
        ReportButton.IsEnabled = true;
    }
}
