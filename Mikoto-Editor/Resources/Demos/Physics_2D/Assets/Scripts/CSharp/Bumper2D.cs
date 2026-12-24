using Mikoto;

/// <summary>Flashes its sprite when something lands on it ( OnCollisionEnter ), brighter the
/// harder the hit.</summary>
[RequireComponent(typeof(SpriteRenderer))]
public sealed class Bumper2D : Behaviour
{
    [Tooltip("Impact speed, in metres per second, that flashes fully.")]
    public float FullFlashSpeed = 8.0f;

    [Tooltip("Seconds the flash takes to fade.")]
    public float FadeSeconds = 0.4f;

    private SpriteRenderer _sprite = null!;
    private float _flash;

    private void Start() => _sprite = GetComponent<SpriteRenderer>()!;

    private void OnCollisionEnter(Collision collision)
    {
        float speed = MathF.Sqrt(collision.RelativeVelocity.X * collision.RelativeVelocity.X + collision.RelativeVelocity.Y * collision.RelativeVelocity.Y);
        _flash = MathF.Max(_flash, MathF.Min(1.0f, speed / FullFlashSpeed + 0.3f));
    }

    private void Update()
    {
        _flash = MathF.Max(0.0f, _flash - Time.DeltaTime / FadeSeconds);
        _sprite.Color = Color.Lerp(new Color(1.0f, 1.0f, 1.0f, 1.0f), new Color(1.0f, 0.55f, 0.2f, 1.0f), _flash);
    }
}
