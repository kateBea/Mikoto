using Mikoto;

/// <summary>A coin or gem: it bobs, and hides itself when the player comes within Radius
/// metres, counting into PickupCounter. Its spin is the sprite's default animation.</summary>
public sealed class Pickup : Behaviour
{
    public Actor? Player;

    public float Radius = 0.7f;

    [Tooltip("Points this pickup is worth.")]
    public int Value = 1;

    public float BobHeight = 0.08f;

    private Vector3 _home;

    private void Start() => _home = Transform.Position;

    private void Update()
    {
        Transform.Position = _home + new Vector3(0.0f, BobHeight * MathF.Sin((float)Time.Elapsed * 4.0f + _home.X), 0.0f);

        if (Player?.Transform is not Transform player)
        {
            return;
        }

        // The player's pivot is at its feet; measure to the middle of its body.
        Vector3 offset = player.Position + new Vector3(0.0f, 0.6f, 0.0f) - Transform.Position;

        if (offset.X * offset.X + offset.Y * offset.Y < Radius * Radius)
        {
            PickupCounter.Score += Value;
            Actor.SetActive(false);
        }
    }
}
