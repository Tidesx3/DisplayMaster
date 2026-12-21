namespace DisplayMaster.Services;

/// <summary>
/// "0.7.2", or "0.7.2-test3" for a test build that never goes to GitHub: newer than 0.7.1, older than
/// the 0.7.2 it leads up to. The same order as compare_versions in windows/host/src/core/version.h.
/// </summary>
public sealed record ProductVersion(int Major, int Minor, int Patch, int? Test = null) : IComparable<ProductVersion>
{
    /// <summary>Also "v1.2.3" (a release's tag) and "1.2.3+abc" (with the commit); null if it isn't a version.</summary>
    public static ProductVersion? Parse(string? text)
    {
        var parts = (text ?? "").Trim().TrimStart('v', 'V').Split('+')[0].Split('-', 2);
        if (!Version.TryParse(parts[0], out var v)) return null;
        int? test = null;
        if (parts.Length == 2)
        {
            if (!parts[1].StartsWith("test", StringComparison.Ordinal) || !int.TryParse(parts[1].AsSpan(4), out var n)) return null;
            test = n;
        }
        return new ProductVersion(v.Major, v.Minor, Math.Max(0, v.Build), test);
    }

    public int CompareTo(ProductVersion? other) => other is null ? 1 :
        (Major, Minor, Patch, Test ?? int.MaxValue).CompareTo((other.Major, other.Minor, other.Patch, other.Test ?? int.MaxValue));

    public override string ToString() => $"{Major}.{Minor}.{Patch}" + (Test is { } n ? $"-test{n}" : "");
}
