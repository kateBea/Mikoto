using Mikoto;

/// <summary>The pause menu, built in code: UiBuilder writes its RML and LoadRml shows it, with no
/// file. "Save as RML" writes it to UI/PauseMenu.rml to go on editing it as markup ( the editor's
/// Inspector can do the same with Save as file ).</summary>
public sealed class PauseMenu : Behaviour
{
    private const string SavedPath = "Assets/UI/PauseMenu.rml";

    private UiDocument? _ui;

    private void Start()
    {
        _ui = Actor.GetComponent<UiDocument>();
        _ui?.LoadRml(Build());
    }

    private static string Build() =>
        new UiBuilder()
            .Title("Pause")
            .StyleSheet("Common.rcss")
            .StyleSheet("Game.rcss")
            .Style("body { width: 100%; height: 100%; background-color: #02030660; backdrop-filter: blur( 6dp ); }\n" +
                   "#card { position: absolute; left: 50%; top: 50%; width: 440dp; margin-left: -220dp; margin-top: -210dp;" +
                   " padding: 32dp; background-color: #121620f2; border-radius: 16dp; animation: rise 0.3s cubic-out; }\n" +
                   ".note { font-size: 16dp; color: #8b93a3; }")
            .Body(body => body
                .Div("card", "", card => card
                    .Heading("Paused")
                    .Paragraph("This menu is built by PauseMenu.cs with UiBuilder.", classes: "note")
                    .Button("resume", "Resume", "wide")
                    .Button("save", "Save as RML", "wide secondary")
                    .Button("title", "Quit to title", "wide secondary")))
            .Build();

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        if (Input.GetKeyDown(Key.Escape) && GameState.Mode is GameMode.Playing or GameMode.Paused)
        {
            GameState.SetMode(GameState.Mode == GameMode.Paused ? GameMode.Playing : GameMode.Paused);

            if (GameState.Mode == GameMode.Paused)
            {
                _ui.Focus("resume");
            }
        }

        _ui.Visible = GameState.Mode == GameMode.Paused;

        if (!_ui.Visible)
        {
            return;
        }

        if (_ui.WasClicked("resume"))
        {
            GameState.SetMode(GameMode.Playing);
        }

        if (_ui.WasClicked("save"))
        {
            GameState.Toast(_ui.SaveRml(SavedPath) ? $"Saved {SavedPath}" : "Could not save the menu.");
        }

        if (_ui.WasClicked("title"))
        {
            GameState.Reset();
            GameState.SetMode(GameMode.Title);
        }
    }
}
