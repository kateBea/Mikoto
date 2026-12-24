using Mikoto;

/// <summary>The game: on the player, next to ThirdPersonPlayer. The turrets' bolts are triggers;
/// one that reaches the player costs a life ( OnTriggerEnter ) and is destroyed.</summary>
public sealed class PlayerHealth : Behaviour
{
    // The turrets' bolts are copies of their "Bolt" template.
    private const string BoltPrefix = "Bolt";

    public int Lives { get; private set; }

    private float _shield;
    private float _shieldSeconds;

    public void Restore(int lives, float shieldSeconds)
    {
        Lives = lives;
        _shieldSeconds = shieldSeconds;
        _shield = 0.0f;
    }

    private void Update() => _shield = MathF.Max(0.0f, _shield - Time.DeltaTime);

    private void OnTriggerEnter(Collider other)
    {
        if (!other.Actor.Name.StartsWith(BoltPrefix, StringComparison.Ordinal))
        {
            return;
        }

        Actor.Destroy(other.Actor);

        if (_shield > 0.0f || Lives <= 0)
        {
            return;
        }

        --Lives;
        _shield = _shieldSeconds;
    }
}
