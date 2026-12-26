using Mikoto;

/// <summary>The score the pickups add up, for the interface.</summary>
public sealed class PickupCounter : Behaviour
{
    public static int Score;

    private void Awake()
    {
        Score = 0;
        Demo.AddControls(panel => panel.Readout("Score", () => Score.ToString()));
        Demo.AddKey("A D", "Walk");
        Demo.AddKey("Space", "Jump");
        Demo.AddKey("E", "Place a crate");
        Demo.AddKey("Q", "Take it away");
    }
}
