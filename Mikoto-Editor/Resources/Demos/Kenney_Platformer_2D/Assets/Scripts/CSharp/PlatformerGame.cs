using Mikoto;

/// <summary>The platformer's Game Instance: lives, coins and the unlocked levels
/// last across scene changes. Menus and levels reach it with GameInstance.Get.</summary>
public sealed class PlatformerGame : GameInstance
{
    public const int StartLives = 3;

    /// <summary>The level scenes, in play order; the main menu's level list shows their names.</summary>
    public static readonly string[] LevelScenes = ["Scene/Level_1.mktscn", "Scene/Level_2.mktscn"];
    public static readonly string[] LevelNames = ["1  Grassland", "2  Sky Climb"];

    public const string MenuScene = "Scene/MainMenu.mktscn";

    // Every scene change fades through black for this long.
    public const float FadeSeconds = 0.4f;

    public int Lives { get; private set; } = StartLives;
    public int Coins { get; private set; }
    public int CurrentLevel { get; private set; }
    public int UnlockedLevels { get; private set; } = 1;

    private void Awake() => GameSettings.Load();

    public void StartLevel(int index)
    {
        CurrentLevel = Math.Clamp(index, 0, LevelScenes.Length - 1);
        Lives = StartLives;
        Coins = 0;
        SceneManager.LoadScene(LevelScenes[CurrentLevel], FadeSeconds);
    }

    public void RestartLevel() => StartLevel(CurrentLevel);

    public bool HasNextLevel => CurrentLevel + 1 < LevelScenes.Length;

    public void CompleteLevel() => UnlockedLevels = Math.Max(UnlockedLevels, Math.Min(CurrentLevel + 2, LevelScenes.Length));

    public void NextLevel() => StartLevel(CurrentLevel + 1);

    public void ToMenu() => SceneManager.LoadScene(MenuScene, FadeSeconds);

    public void AddCoins(int value) => Coins += value;

    /// <returns>Whether a life is left.</returns>
    public bool LoseLife()
    {
        Lives = Math.Max(0, Lives - 1);
        return Lives > 0;
    }

    /// <summary>A level started from the editor's Play without the menu.</summary>
    public void AdoptLevel(string scene)
    {
        int index = Array.IndexOf(LevelScenes, scene);

        if (index >= 0)
        {
            CurrentLevel = index;
            UnlockedLevels = Math.Max(UnlockedLevels, index + 1);
        }
    }
}
