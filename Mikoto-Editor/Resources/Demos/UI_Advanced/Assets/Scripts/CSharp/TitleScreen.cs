using System.Globalization;
using Mikoto;

/// <summary>The title screen: tabs switch in markup alone ( data-event-click="tab = 'settings'" ),
/// the settings bind both ways to the data model ( data-value, data-checked ), and this applies
/// them to GameSettings. Start begins the game.</summary>
public sealed class TitleScreen : Behaviour
{
    private static readonly (string Role, string Name)[] Credits =
    {
        ("Engine", "Mikoto"),
        ("Interface", "RmlUi"),
        ("Fonts", "Open Sans, Noto Sans JP"),
        ("Character", "Mixamo X Bot"),
        ("Design", "You, after editing Title.rml"),
        ("Music", "The hum of the GPU"),
        ("Testing", "Everyone who pressed Play"),
        ("Thanks", "You, for reading the credits"),
    };

    private static readonly string[] Qualities = { "Low", "Medium", "High", "Ultra" };

    private UiDocument? _ui;

    private void Start()
    {
        _ui = Actor.GetComponent<UiDocument>();
        GameState.Player = Actor.Find("Player / WASD walk, Shift run, Space jump")?.GetComponent<ThirdPersonPlayer>();
        GameState.Reset();
        GameState.SetMode(GameMode.Title);

        if (_ui == null)
        {
            return;
        }

        _ui.SetNumber("volume", GameSettings.MasterVolume);
        _ui.SetNumber("music", GameSettings.GetVolume("music"));
        _ui.SetBool("vsync", GameSettings.VSync);
        _ui.SetString("quality", GameSettings.QualityPreset == QualityPreset.Custom ? "High" : GameSettings.QualityPreset.ToString());

        _ui.SetListCount("credits", (uint)Credits.Length);

        for (var index = 0; index < Credits.Length; ++index)
        {
            _ui.SetListString("credits", (uint)index, "role", Credits[index].Role);
            _ui.SetListString("credits", (uint)index, "name", Credits[index].Name);
        }
    }

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        _ui.Visible = GameState.Mode == GameMode.Title;

        if (!_ui.Visible)
        {
            return;
        }

        if (_ui.WasClicked("start"))
        {
            GameState.SetMode(GameMode.Playing);
            GameState.Toast("Find the crystals!");
        }

        if (_ui.WasClicked("apply"))
        {
            Apply();
        }

        if (_ui.WasClicked("quit"))
        {
            Application.Quit();
        }
    }

    private void Apply()
    {
        GameSettings.MasterVolume = (float)_ui!.GetNumber("volume");
        GameSettings.SetVolume("music", (float)_ui.GetNumber("music"));
        GameSettings.VSync = _ui.GetBool("vsync");

        var quality = System.Array.IndexOf(Qualities, _ui.GetString("quality"));

        if (quality >= 0)
        {
            GameSettings.QualityPreset = (QualityPreset)quality;
        }

        _ui.SetBool("saved", GameSettings.Save());
    }
}
