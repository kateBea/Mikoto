using Mikoto;

/// <summary>A coin: spins, and when the player walks into it ( a trigger ) it counts in the
/// level's GameState and hides.</summary>
public sealed class Coin : Behaviour
{
    public float DegreesPerSecond = 140.0f;

    private void Update() => Transform.Rotate(new Vector3(0.0f, DegreesPerSecond * Time.DeltaTime, 0.0f));

    private void OnTriggerEnter(Collider other)
    {
        if (!other.Actor.Name.StartsWith("Player", StringComparison.Ordinal))
        {
            return;
        }

        GameState.Get<LevelState>()?.Collect();
        Actor.SetActive(false);
    }
}
