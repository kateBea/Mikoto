using Mikoto;

/// <summary>The title scene: Enter opens the first level, with the loading scene between.
/// Coming back after the last level, the score subsystem still has the totals.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class TitleMenu : Behaviour
{
    public string FirstLevel = "Scene/Level_1.mktscn";
    public string LoadingScene = "Scene/Loading.mktscn";
    public float FadeSeconds = 0.6f;

    private Canvas _canvas = null!;

    private void Start()
    {
        _canvas = GetComponent<Canvas>()!;
        var score = GameInstance.GetSubsystem<ScoreSubsystem>();

        if (score is { LevelsCompleted: > 0 })
        {
            _canvas.SetText("Stats", $"Last run: {score.TotalCoins} coins in {score.LevelsCompleted} levels");
        }

        // A level change fades in; the first scene comes up uncovered.
        SceneManager.FadeIn(FadeSeconds);
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.Return) && !SceneManager.IsLoading)
        {
            SceneManager.LoadSceneWithLoadingScreen(FirstLevel, LoadingScene, FadeSeconds);
        }
    }
}
