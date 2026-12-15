using Mikoto;

/// <summary>The main menu: Play opens the level list ( locked levels greyed ), Settings the
/// shared settings screen, Credits the pack's credits, Quit closes the built game. Mouse, keys
/// and a gamepad drive it; Escape or B goes back.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class MainMenu : Behaviour
{
    private enum Screen
    {
        Main,
        Levels,
        Settings,
        Credits,
    }

    private static readonly string[] Panels = ["Main panel", "Levels panel", "Settings panel", "Credits panel"];
    private static readonly string[] FirstControls = ["Play", "Levels", "Window mode", "Credits back"];

    private Canvas _ui = null!;
    private SettingsScreen _settings = null!;
    private Screen _screen;

    private void Start()
    {
        _ui = GetComponent<Canvas>()!;
        _settings = new SettingsScreen(_ui);
        Time.TimeScale = 1.0f;
        FillLevels();
        Show(Screen.Main);
    }

    private void Update()
    {
        bool back = _ui.WasCancelled();
        var game = GameInstance.Get<PlatformerGame>();

        switch (_screen)
        {
            case Screen.Main:
                if (_ui.WasClicked("Play"))
                {
                    Select(Screen.Levels);
                }
                else if (_ui.WasClicked("Settings"))
                {
                    _settings.Fill();
                    Select(Screen.Settings);
                }
                else if (_ui.WasClicked("Credits"))
                {
                    Select(Screen.Credits);
                }
                else if (_ui.WasClicked("Quit"))
                {
                    Application.Quit();
                }

                break;

            case Screen.Levels:
                if (_ui.WasValueChanged("Levels"))
                {
                    ShowLevelInfo(game);
                }

                if (_ui.WasClicked("Start level") && game is not null && _ui.GetSelected("Levels") < game.UnlockedLevels)
                {
                    Sound.Play(Sound.Select);
                    game.StartLevel(_ui.GetSelected("Levels"));
                }
                else if (back || _ui.WasClicked("Levels back"))
                {
                    Select(Screen.Main);
                }

                break;

            case Screen.Settings:
                _settings.Update();

                if (back || _ui.WasClicked("Settings back"))
                {
                    _settings.Save();
                    Select(Screen.Main);
                }

                break;

            case Screen.Credits:
                if (back || _ui.WasClicked("Credits back"))
                {
                    Select(Screen.Main);
                }

                break;
        }
    }

    private void FillLevels()
    {
        var game = GameInstance.Get<PlatformerGame>();
        int unlocked = game?.UnlockedLevels ?? 1;
        var names = PlatformerGame.LevelNames.Select((name, index) => index < unlocked ? name : $"{name}  ( locked )");
        _ui.SetOptions("Levels", string.Join("\n", names));
        _ui.SetSelected("Levels", Math.Min(unlocked, PlatformerGame.LevelNames.Length) - 1);
        ShowLevelInfo(game);
    }

    private void ShowLevelInfo(PlatformerGame? game)
    {
        int index = _ui.GetSelected("Levels");
        bool open = index < (game?.UnlockedLevels ?? 1);
        _ui.SetText("Level info", open ? "Enter, A or a click starts the level." : "Finish the level before to open this one.");
        _ui.SetInteractable("Start level", open);
    }

    private void Select(Screen screen)
    {
        Sound.Play(Sound.Select);
        Show(screen);
    }

    private void Show(Screen screen)
    {
        _screen = screen;

        for (int index = 0; index < Panels.Length; ++index)
        {
            _ui.SetVisible(Panels[index], index == (int)screen);
        }

        _ui.Focus(FirstControls[(int)screen]);
    }
}
