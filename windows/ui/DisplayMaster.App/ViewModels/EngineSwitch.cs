namespace DisplayMaster.ViewModels;

/// <summary>
/// An on/off setting the engine keeps. A change it didn't get (not running, still starting) is
/// sent again with the next status, instead of the switch jumping back. UI thread only.
/// </summary>
/// <param name="send">Sends the value; false if the engine didn't get it.</param>
internal sealed class EngineSwitch(Func<bool, Task<bool>> send)
{
    private bool? _unsent;  // the user's change, until the engine has it
    private bool _sending;

    /// <summary>The user flipped the switch.</summary>
    public void Set(bool value)
    {
        _unsent = value;
        _ = SendAsync();
    }

    /// <summary>
    /// The engine reported its value. True if the switch should show it, false while a change by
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
                if (_unsent == value) _unsent = null;  // else flipped again in the meantime
            }
        }
        finally
        {
            _sending = false;
        }
    }
}
