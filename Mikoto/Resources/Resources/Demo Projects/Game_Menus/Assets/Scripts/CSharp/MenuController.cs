using Mikoto;

/// <summary>A game's menus on one canvas: a main menu with a level list, a settings
/// screen of dropdowns, toggles and a slider wired to GameSettings, a credits screen the script
/// builds itself with AddElement, and a pause menu. The mouse, the keyboard ( arrows, Enter,
/// Escape, Tab ) and a gamepad ( D-pad or stick, A, B, the shoulders ) all drive it.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class MenuController : Behaviour
{
    private enum Screen
    {
        Main,
        Settings,
        Credits,
        Playing,
        Paused,
    }

    // The panels, by element name; each screen shows one.
    private const string MainPanel = "Main menu";
    private const string SettingsPanel = "Settings";
    private const string CreditsPanel = "Credits";
    private const string PausePanel = "Pause menu";
    private const string PlayingPanel = "Playing";

    private static readonly string[] LevelBlurbs =
    [
        "Rolling hills and a gentle start.",
        "Dark tunnels, low ceilings, glowing gems.",
        "Floating platforms high above the clouds.",
        "The last climb: spikes, saws and a flag at the top.",
    ];

    private static readonly int[] FrameCaps = [0, 30, 60, 120, 144];

    private Canvas _ui = null!;
    private Screen _screen;
    private Screen _settingsReturn = Screen.Main;
    private bool _creditsBuilt;

    private void Start()
    {
        _ui = GetComponent<Canvas>()!;
        FillSettings();
        Show(Screen.Main);
    }

    private void Update()
    {
        // Read every frame, so a cancel never waits for the screen that wants it.
        bool back = _ui.WasCancelled();

        switch (_screen)
        {
            case Screen.Main:
                UpdateMain();
                break;
            case Screen.Settings:
                UpdateSettings(back);
                break;
            case Screen.Credits:
                if (back || _ui.WasClicked("Credits back"))
                {
                    Show(Screen.Main);
                }

                break;
            case Screen.Playing:
                // Nothing on screen has the focus while playing, so the pause key comes from Input.
                if (Input.GetKeyDown(Key.Escape) || Input.GetGamepadButtonDown(GamepadButton.Start))
                {
                    Show(Screen.Paused);
                }

                break;
            case Screen.Paused:
                UpdatePause(back);
                break;
        }
    }

    private void UpdateMain()
    {
        if (_ui.WasValueChanged("Levels"))
        {
            _ui.SetText("Level blurb", LevelBlurbs[_ui.GetSelected("Levels")]);
        }

        if (_ui.WasClicked("Play"))
        {
            _ui.SetText("Playing title", $"Playing: {_ui.GetOption("Levels", _ui.GetSelected("Levels"))}   ( Escape or Start pauses )");
            Show(Screen.Playing);
        }
        else if (_ui.WasClicked("Open settings"))
        {
            _settingsReturn = Screen.Main;
            Show(Screen.Settings);
        }
        else if (_ui.WasClicked("Open credits"))
        {
            Show(Screen.Credits);
        }
        else if (_ui.WasClicked("Quit"))
        {
            Application.Quit();
        }
    }

    private void UpdatePause(bool back)
    {
        if (back || _ui.WasClicked("Resume"))
        {
            Show(Screen.Playing);
        }
        else if (_ui.WasClicked("Pause settings"))
        {
            _settingsReturn = Screen.Paused;
            Show(Screen.Settings);
        }
        else if (_ui.WasClicked("Main menu"))
        {
            Show(Screen.Main);
        }
    }

    private void UpdateSettings(bool back)
    {
        if (_ui.WasValueChanged("Window mode"))
        {
            GameSettings.WindowMode = (WindowMode)_ui.GetSelected("Window mode");
        }

        if (_ui.WasValueChanged("Resolution"))
        {
            int index = _ui.GetSelected("Resolution");
            GameSettings.SetResolution(GameSettings.GetResolutionWidth(index), GameSettings.GetResolutionHeight(index));
        }

        if (_ui.WasValueChanged("Quality"))
        {
            GameSettings.QualityPreset = (QualityPreset)_ui.GetSelected("Quality");
        }

        if (_ui.WasValueChanged("Frame cap"))
        {
            GameSettings.FrameCap = FrameCaps[_ui.GetSelected("Frame cap")];
        }

        if (_ui.WasValueChanged("VSync"))
        {
            GameSettings.VSync = _ui.GetValue("VSync") > 0.5f;
        }

        if (_ui.WasValueChanged("Bloom"))
        {
            GameSettings.Bloom = _ui.GetValue("Bloom") > 0.5f;
        }

        if (_ui.WasValueChanged("Volume"))
        {
            GameSettings.MasterVolume = _ui.GetValue("Volume");
        }

        _ui.SetText("Volume label", $"Master volume  {GameSettings.MasterVolume * 100.0f:0} %");

        if (back || _ui.WasClicked("Settings back"))
        {
            GameSettings.Save();
            Show(_settingsReturn);
        }
    }

    /// <summary>The settings controls start from the saved values; the resolutions come from the display.</summary>
    private void FillSettings()
    {
        var resolutions = new List<string>();

        for (int index = 0; index < GameSettings.ResolutionCount; ++index)
        {
            resolutions.Add($"{GameSettings.GetResolutionWidth(index)} x {GameSettings.GetResolutionHeight(index)}");
        }

        _ui.SetOptions("Resolution", string.Join("\n", resolutions));
        _ui.SetSelected("Resolution", Math.Max(0, resolutions.IndexOf($"{GameSettings.Width} x {GameSettings.Height}")));
        _ui.SetSelected("Window mode", (int)GameSettings.WindowMode);
        _ui.SetSelected("Quality", Math.Min((int)GameSettings.QualityPreset, _ui.GetOptionCount("Quality") - 1));
        _ui.SetSelected("Frame cap", Math.Max(0, Array.IndexOf(FrameCaps, GameSettings.FrameCap)));
        _ui.SetValue("VSync", GameSettings.VSync ? 1.0f : 0.0f);
        _ui.SetValue("Bloom", GameSettings.Bloom ? 1.0f : 0.0f);
        _ui.SetValue("Volume", GameSettings.MasterVolume);

        // Filling the controls is not the player changing them.
        foreach (string control in new[] { "Resolution", "Window mode", "Quality", "Frame cap", "VSync", "Bloom", "Volume" })
        {
            _ = _ui.WasValueChanged(control);
        }
    }

    /// <summary>Credits are built here rather than in the editor, to show AddElement.</summary>
    private void BuildCredits()
    {
        var dark = new Color(0.05f, 0.06f, 0.08f, 0.9f);
        _ui.AddElement(CreditsPanel, CanvasElementType.Panel, new Vector2(560, 200), new Vector2(800, 620), "");
        _ui.SetColor(CreditsPanel, dark);

        string[] lines =
        [
            "CREDITS",
            "Engine: Mikoto",
            "Menus: the canvas's widgets",
            "Art for the platformers: Kenney ( kenney.nl ), CC0",
            "Built at runtime with Canvas.AddElement",
        ];

        for (int index = 0; index < lines.Length; ++index)
        {
            string name = $"Credits line {index + 1}";
            _ui.AddElement(name, CanvasElementType.Text, new Vector2(60, 50 + index * 70), new Vector2(680, 60), lines[index]);
            _ui.SetFontSize(name, index == 0 ? 48 : 28);
            _ui.SetParent(name, CreditsPanel);
        }

        _ui.AddElement("Credits back", CanvasElementType.Button, new Vector2(280, 520), new Vector2(240, 64), "Back");
        _ui.SetParent("Credits back", CreditsPanel);
        _creditsBuilt = true;
    }

    private void Show(Screen screen)
    {
        if (screen == Screen.Credits && !_creditsBuilt)
        {
            BuildCredits();
        }

        _screen = screen;
        _ui.SetVisible(MainPanel, screen == Screen.Main);
        _ui.SetVisible(SettingsPanel, screen == Screen.Settings);
        _ui.SetVisible(PausePanel, screen == Screen.Paused);
        _ui.SetVisible(PlayingPanel, screen == Screen.Playing);

        if (_creditsBuilt)
        {
            _ui.SetVisible(CreditsPanel, screen == Screen.Credits);
        }

        // The game slows to a stop behind the pause menu.
        Time.TimeScale = screen == Screen.Paused ? 0.0f : 1.0f;

        string first = screen switch
        {
            Screen.Main => "Play",
            Screen.Settings => "Window mode",
            Screen.Credits => "Credits back",
            Screen.Paused => "Resume",
            _ => "",
        };

        if (first.Length > 0)
        {
            _ui.Focus(first);
        }
    }
}
