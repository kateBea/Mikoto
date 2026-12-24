using Mikoto;

/// <summary>The levels' GameMode ( the project's default ): created with each level. It ends the
/// level: the coins go to the score subsystem and the next scene opens with a fade.</summary>
public sealed class LevelMode : GameMode
{
    public bool IsComplete { get; private set; }

    public void Complete(string nextScene, float fadeSeconds)
    {
        if (IsComplete)
        {
            return;
        }

        IsComplete = true;
        GameInstance.GetSubsystem<ScoreSubsystem>()?.CompleteLevel(GameState.Get<LevelState>()?.Coins ?? 0);
        SceneManager.LoadScene(nextScene, fadeSeconds);
    }
}
