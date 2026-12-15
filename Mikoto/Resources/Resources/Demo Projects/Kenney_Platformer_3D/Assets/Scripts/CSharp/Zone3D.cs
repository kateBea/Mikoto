using Mikoto;

/// <summary>A box-shaped zone around its actor that reacts to the player inside it: a coin or
/// jewel, spikes or a saw, a spring, or the goal flag. It measures against Player3D directly,
/// so it needs no physics body and follows its actor when that moves.</summary>
public sealed class Zone3D : Behaviour
{
    public enum Kind
    {
        Coin,
        Hazard,
        Spring,
        Goal,
    }

    public Kind Role = Kind.Coin;

    [Tooltip("Half the zone's size, in metres, about its centre.")]
    public Vector3 HalfExtents = new(0.4f, 0.5f, 0.4f);

    [Tooltip("The zone's centre above the actor's origin.")]
    public Vector3 Center = new(0.0f, 0.4f, 0.0f);

    [Tooltip("Coins: how many it is worth. Springs: the launch speed.")]
    public float Amount = 1.0f;

    // A spring fires again only after this long, while the launch waits for its physics step.
    private const float SpringRearmSeconds = 0.3f;

    private bool _inside;
    private float _rearm;

    private void Update()
    {
        if (Player3D.Instance is not Player3D player || LevelFlow.Current is { IsPlaying: false })
        {
            return;
        }

        // The player's body: a point a little above its feet.
        Vector3 offset = player.Transform.Position + new Vector3(0.0f, 0.5f, 0.0f) - (Transform.Position + Center);
        bool inside = MathF.Abs(offset.X) < HalfExtents.X && MathF.Abs(offset.Y) < HalfExtents.Y + 0.5f && MathF.Abs(offset.Z) < HalfExtents.Z;
        bool entered = inside && !_inside;
        _inside = inside;
        _rearm = MathF.Max(0.0f, _rearm - Time.DeltaTime);

        switch (Role)
        {
            case Kind.Coin when entered:
                GameInstance.Get<PlatformerGame>()?.AddCoins((int)Amount);
                Sound.Play(Amount > 1.0f ? Sound.Gem : Sound.Coin);
                Actor.SetActive(false);
                break;
            case Kind.Hazard when inside:
                player.Hurt();
                break;
            // Whenever the player stands on it: one who lands on it from a jump was still in the
            // air on entering, and a launch needs the ground under the controller.
            case Kind.Spring when inside && player.IsGrounded && _rearm <= 0.0f:
                player.Bounce(Amount);
                _rearm = SpringRearmSeconds;
                break;
            case Kind.Goal when entered:
                LevelFlow.Current?.Complete();
                break;
        }
    }
}
