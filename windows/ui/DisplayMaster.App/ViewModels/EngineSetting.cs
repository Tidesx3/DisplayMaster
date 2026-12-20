namespace DisplayMaster.ViewModels;

/// <summary>
/// A setting the engine keeps. A change it didn't get (not running, still starting) is sent again
/// with the next status, instead of getting lost or jumping back. UI thread only.
/// </summary>
/// <param name="send">Sends the value; false if the engine didn't get it.</param>
internal sealed class EngineSetting<T>(Func<T, Task<bool>> send) where T : struct
{
    private T? _unsent;  // the user's change, until the engine has it
    private bool _sending;

    /// <summary>The user changed it.</summary>
    public void Set(T value)
    {
        _unsent = value;
        _ = SendAsync();
    }

    /// <summary>
    /// The engine reported its value. True if the app should show it, false while a change by
    /// the user is still on its way.
    /// </summary>
    public bool OnStatus()
    {
        if (_unsent is null) return true;
        _ = SendAsync();
        return false;
    }

    private async Task SendAsync()
    {
        if (_sending) return;
        _sending = true;
        try
        {
            while (_unsent is { } value)
            {
                if (!await send(value)) return;
                if (EqualityComparer<T?>.Default.Equals(_unsent, value)) _unsent = null;  // else changed again in the meantime
            }
        }
        finally
        {
            _sending = false;
        }
    }
}
