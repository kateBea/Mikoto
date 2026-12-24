using Mikoto;

/// <summary>A level's screens on its HUD canvas: the HUD itself ( coins, lives ), the pause menu
/// ( Escape or the gamepad's Start ), the settings screen from it, level complete and game over.
/// Gameplay reports to it through Current.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class LevelFlow : Behaviour
{
    private enum Screen
    {
        Playing,
        Paused,
        Settings,
        Complete,
        GameOver,
    }

    private static readonly string[] Panels = ["HUD panel", "Pause panel", "Settings panel", "Complete panel", "Game over panel"];
    private static readonly string[] FirstControls = ["", "Resume", "Window mode", "Next level", "Retry"];

    [Tooltip("This level's scene, so Play from the editor knows which level it is.")]
    public string ScenePath = "Scene/Level_1.mktscn";

    public static LevelFlow? Current { get; private set; }

    private Canvas _ui = null!;
    private SettingsScreen _settings = null!;
    private Screen _screen;

    public bool IsPlaying => _screen == Screen.Playing;

    private void Awake() => Current = this;

    private void OnDestroy()
    {
        if (Current == this)
        {
            Current = null;
        }
    }

    private void Start()
    {
        _ui = GetComponent<Canvas>()!;
        _settings = new SettingsScreen(_ui);
        GameInstance.Get<PlatformerGame>()?.AdoptLevel(ScenePath);
        Show(Screen.Playing);
    }

    private void Update()
    {
        bool back = _ui.WasCancelled();
        var game = GameInstance.Get<PlatformerGame>();

        switch (_screen)
        {
            case Screen.Playing:
                // Nothing on screen has the focus while playing: the pause keys come from Input.
                if (Input.GetKeyDown(Key.Escape) || Input.GetGamepadButtonDown(GamepadButton.Start))
                {
                    Show(Screen.Paused);
                }

                break;

            case Screen.Paused:
                if (back || _ui.WasClicked("Resume"))
                {
                    Show(Screen.Playing);
                }
                else if (_ui.WasClicked("Pause settings"))
                {
                    _settings.Fill();
                    Show(Screen.Settings);
                }
                else if (_ui.WasClicked("Restart"))
                {
                    game?.RestartLevel();
                }
                else if (_ui.WasClicked("Quit to menu"))
                {
                    game?.ToMenu();
                }

                break;

            case Screen.Settings:
                _settings.Update();

                if (back || _ui.WasClicked("Settings back"))
                {
                    _settings.Save();
                    Show(Screen.Paused);
                }

                break;

            case Screen.Complete:
                if (_ui.WasClicked("Next level"))
                {
                    game?.NextLevel();
                }
                else if (_ui.WasClicked("Complete menu"))
                {
                    game?.ToMenu();
                }

                break;

            case Screen.GameOver:
                if (_ui.WasClicked("Retry"))
                {
                    game?.RestartLevel();
                }
                else if (_ui.WasClicked("Game over menu"))
                {
                    game?.ToMenu();
                }

                break;
        }

        _ui.SetText("Coins", $"x {game?.Coins ?? 0}");
        _ui.SetText("Lives", $"x {game?.Lives ?? PlatformerGame.StartLives}");
    }

    /// <summary>The player reached the flag.</summary>
    public void Complete()
    {
        if (_screen != Screen.Playing)
        {
            return;
        }

        var game = GameInstance.Get<PlatformerGame>();
        game?.CompleteLevel();
        Sound.Play(Sound.Win);
        _ui.SetText("Complete text", $"Coins collected: {game?.Coins ?? 0}");
        _ui.SetVisible("Next level", game?.HasNextLevel ?? false);
        FirstControls[(int)Screen.Complete] = game?.HasNextLevel ?? false ? "Next level" : "Complete menu";
        Show(Screen.Complete);
    }

    /// <summary>The player lost a life; true when the level goes on ( respawn ).</summary>
    public bool LoseLife()
    {
        var game = GameInstance.Get<PlatformerGame>();
        Sound.Play(Sound.Hurt);

        if (game is null || game.LoseLife())
        {
            return true;
        }

        Show(Screen.GameOver);
        return false;
    }

    private void Show(Screen screen)
    {
        _screen = screen;

        for (int index = 0; index < Panels.Length; ++index)
        {
            _ui.SetVisible(Panels[index], index == (int)screen || (index == 0 && screen != Screen.Settings));
        }

        // The world stops behind every screen but the game itself.
        Time.TimeScale = screen == Screen.Playing ? 1.0f : 0.0f;

        if (FirstControls[(int)screen].Length > 0)
        {
            _ui.Focus(FirstControls[(int)screen]);
        }
    }
}
