using Mikoto;

/// <summary>The HUD: the score the pickups add up, and the controls.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class PickupCounter : Behaviour
{
    public static int Score;

    private Canvas _canvas = null!;

    private void Start()
    {
        Score = 0;
        _canvas = GetComponent<Canvas>()!;
    }

    private void Update() => _canvas.SetText("Score", $"Score: {Score}");
}
