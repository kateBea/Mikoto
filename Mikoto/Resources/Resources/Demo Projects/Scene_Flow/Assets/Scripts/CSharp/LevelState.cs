using Mikoto;

/// <summary>The levels' GameState: what this level's scripts share, rebuilt with each level.</summary>
public sealed class LevelState : GameState
{
    public int Coins { get; private set; }

    public void Collect() => ++Coins;
}
