using Mikoto;

/// <summary>Walks back and forth over Distance metres from where it starts, flipping the
/// sprite to face its way. Its walk cycle is the sprite's default animation.</summary>
[RequireComponent(typeof(SpriteRenderer))]
public sealed class Patrol : Behaviour
{
    public float Distance = 3.0f;

    [Tooltip("Metres per second.")]
    public float Speed = 1.5f;

    [Tooltip("True when the art faces left, as Kenney's enemies do.")]
    public bool ArtFacesLeft = true;

    private SpriteRenderer _sprite = null!;
    private float _home;
    private float _direction = 1.0f;

    private void Start()
    {
        _sprite = GetComponent<SpriteRenderer>()!;
        _home = Transform.Position.X;
    }

    private void Update()
    {
        Vector3 position = Transform.Position;
        position.X += _direction * Speed * Time.DeltaTime;

        if (MathF.Abs(position.X - _home - Distance * 0.5f) > Distance * 0.5f)
        {
            _direction = -_direction;
            position.X = Math.Clamp(position.X, _home, _home + Distance);
        }

        Transform.Position = position;
        _sprite.FlipX = (_direction > 0.0f) == ArtFacesLeft;
    }
}
