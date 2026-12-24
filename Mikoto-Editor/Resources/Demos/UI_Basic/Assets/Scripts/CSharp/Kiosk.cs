using Mikoto;

/// <summary>A kiosk's panel, driven from C#: buttons polled by id, a data event, a text field and
/// values bound through the document's data model. The Lua and C++ kiosks run the same class.</summary>
public sealed class Kiosk : Behaviour
{
    // Ten clicks light the +1 button up.
    private const int HotClicks = 10;

    private UiDocument? _ui;
    private int _clicks;

    private void Start()
    {
        _ui = Actor.GetComponent<UiDocument>();
        _ui?.SetString("language", "C#");
    }

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        if (_ui.WasClicked("add"))
        {
            _clicks++;
            _ui.SetNumber("clicks", _clicks);
            _ui.SetClass("add", "hot", _clicks >= HotClicks);
        }

        // Reset is a data event ( data-event-click="reset()" ): queued until taken.
        while (_ui.TakeEvent("reset"))
        {
            _clicks = 0;
            _ui.SetNumber("clicks", 0);
            _ui.SetClass("add", "hot", false);
            _ui.SetText("status", "Reset by a data event.");
        }

        if (_ui.WasClicked("greet"))
        {
            var name = _ui.GetValue("name");
            _ui.SetText("status", name.Length > 0 ? $"Hello, {name}, from C#!" : "Type a name first.");
        }

        // The bar fills and empties: a bound value, set every frame.
        _ui.SetNumber("charge", 0.5 + 0.5 * System.Math.Sin(Time.Elapsed));
    }
}
