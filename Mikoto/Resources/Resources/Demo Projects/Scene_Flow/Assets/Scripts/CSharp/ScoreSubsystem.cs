using Mikoto;

/// <summary>A game instance subsystem: created once with the Game Instance, with no setting,
/// because every GameInstanceSubsystem class is. It keeps the score across levels.</summary>
public sealed class ScoreSubsystem : GameInstanceSubsystem
{
    public int TotalCoins { get; private set; }
    public int LevelsCompleted { get; private set; }

    public void CompleteLevel(int coins)
    {
        TotalCoins += coins;
        ++LevelsCompleted;
    }
}
