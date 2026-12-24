using Mikoto;

/// <summary>The main menu: shown at Play start and with Esc. Play hides it and shows the HUD,
/// the slider sets the master volume and Quit closes a built game. While it shows, gameplay time
/// stops ( Time.TimeScale ) and the player stands still.</summary>
public sealed class MainMenu : Behaviour
{
    private UiDocument? _menu;
    private UiDocument? _hud;
    private Behaviour? _player;

    private void Start()
    {
        _menu = Actor.GetComponent<UiDocument>();
        _hud = Actor.Find("HUD")?.GetComponent<UiDocument>();
        _player = Actor.Find("Player / WASD walk, Shift run, Space jump")?.GetComponent<ThirdPersonPlayer>();

        _menu?.SetValue("volume", GameSettings.MasterVolume.ToString(System.Globalization.CultureInfo.InvariantCulture));
        Show(true);
    }

    private void Update()
    {
        if (_menu == null)
        {
            return;
        }

        if (Input.GetKeyDown(Key.Escape))
        {
            Show(!_menu.Visible);
        }

        if (!_menu.Visible)
        {
            return;
        }

        if (_menu.WasClicked("play"))
        {
            Show(false);
        }

        if (_menu.WasChanged("volume") &&
            float.TryParse(_menu.GetValue("volume"), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var volume))
        {
            GameSettings.MasterVolume = volume;
        }

        if (_menu.WasClicked("quit"))
        {
            Application.Quit();
        }
    }

    private void Show(bool menu)
    {
        _menu!.Visible = menu;

        if (_hud != null)
        {
            _hud.Visible = !menu;
        }

        if (_player != null)
        {
            _player.Enabled = !menu;
        }

        Time.TimeScale = menu ? 0.0f : 1.0f;

        if (menu)
        {
            _menu.Focus("play");
        }
    }
}
