using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Foundation;

namespace DisplayMaster.Views;

/// <summary>Buttons side by side; what doesn't fit goes to the next line (some languages need more room).</summary>
public sealed partial class WrapRow : Panel
{
    public double Spacing { get; set; }

    protected override Size MeasureOverride(Size available)
    {
        foreach (var child in Children) child.Measure(available);
        return Lay(available.Width, place: false);
    }

    protected override Size ArrangeOverride(Size final)
    {
        Lay(final.Width, place: true);
        return final;
    }

    private Size Lay(double width, bool place)
    {
        double x = 0, y = 0, row = 0, widest = 0;
        foreach (var child in Children)
        {
            var size = child.DesiredSize;
            if (x > 0 && x + size.Width > width)
            {
                y += row + Spacing;
                x = row = 0;
            }
            if (place) child.Arrange(new Rect(x, y, size.Width, size.Height));
            row = Math.Max(row, size.Height);
            widest = Math.Max(widest, x + size.Width);
            x += size.Width + Spacing;
        }
        return new Size(widest, y + row);
    }
}
