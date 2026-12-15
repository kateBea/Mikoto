using Mikoto;

/// <summary>The level's HUD: this level's coins from the GameState, the total from the score
/// subsystem ( which outlives levels ) and the play time from the Game Instance.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class Hud : Behaviour
{
    public string LevelName = "Level 1";

    private Canvas _canvas = null!;
    private int _coinsInLevel;

    private void Start()
    {
        _canvas = GetComponent<Canvas>()!;

        // The coins still active when the level starts.
        var coins = Actor.Find("Coins")?.Transform;
        _coinsInLevel = coins?.ChildCount ?? 0;
    }

    private void Update()
    {
        var state = GameState.Get<LevelState>();
        var score = GameInstance.GetSubsystem<ScoreSubsystem>();
        var game = GameInstance.Get<FlowGame>();

        _canvas.SetText("Level", LevelName);
        _canvas.SetText("Coins", $"Coins here: {state?.Coins ?? 0} / {_coinsInLevel}");
        _canvas.SetText("Total", $"Total: {score?.TotalCoins ?? 0} coins, {score?.LevelsCompleted ?? 0} levels, {game?.PlayTime ?? 0:0} s");
    }
}
