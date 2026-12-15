using Mikoto;

/// <summary>A walking enemy: a dynamic body that patrols, turning at walls and ledges. Landed on
/// from above it is stomped ( flattened, then gone ); touched from the side it hurts the player.</summary>
[RequireComponent(typeof(Rigidbody))]
public sealed class Enemy2D : Behaviour
{
    public float Speed = 1.5f;

    [Tooltip("The sheet frames: walking, and flattened after a stomp.")]
    public string FlatFrame = "slime_normal_flat";

    [Tooltip("Kenney's enemies face left in the sheet.")]
    public bool ArtFacesLeft = true;

    [Tooltip("Walkers turn at ledges; fliers ( no gravity ) only at walls.")]
    public bool TurnAtLedges = true;

    private const float LookAhead = 0.45f;
    private const float LedgeDepth = 1.2f;
    private const float WallHeight = 0.3f;
    private const float StompMargin = 0.25f;
    private const float FlatSeconds = 0.5f;

    private Rigidbody _body = null!;
    private SpriteRenderer _sprite = null!;
    private float _direction = -1.0f;
    private float _flat = -1.0f;

    private void Start()
    {
        _body = GetComponent<Rigidbody>()!;
        _sprite = GetComponent<SpriteRenderer>()!;
        _body.FreezeRotation = true;
    }

    private void Update()
    {
        if (_flat >= 0.0f)
        {
            _flat += Time.DeltaTime;

            if (_flat > FlatSeconds)
            {
                Actor.SetActive(false);
            }

            return;
        }

        Vector3 position = Transform.Position;
        Vector3 ahead = position + new Vector3(_direction * LookAhead, 0.0f, 0.0f);
        bool ledge = TurnAtLedges && !Physics.RaycastStatic(ahead + new Vector3(0.0f, 0.2f, 0.0f), new Vector3(0.0f, -1.0f, 0.0f), out _, LedgeDepth);
        bool wall = Physics.RaycastStatic(position + new Vector3(0.0f, WallHeight, 0.0f), new Vector3(_direction, 0.0f, 0.0f), out _, LookAhead);

        if (ledge || wall)
        {
            _direction = -_direction;
        }

        Vector3 velocity = _body.Velocity;
        velocity.X = _direction * Speed;
        _body.Velocity = velocity;
        _sprite.FlipX = (_direction > 0.0f) == ArtFacesLeft;
    }

    private void OnCollisionEnter(Collision collision)
    {
        var player = collision.Actor?.GetComponent<Player2D>();

        if (player is null || _flat >= 0.0f)
        {
            return;
        }

        // From above: the player's feet ( its pivot ) are near this enemy's top.
        float top = Transform.Position.Y + StompMargin;

        if (player.Transform.Position.Y > top)
        {
            player.Bounce();
            Squash();
        }
        else
        {
            player.Hurt();
        }
    }

    private void Squash()
    {
        _flat = 0.0f;
        _sprite.Stop();
        _sprite.Frame = FlatFrame;
        _body.Velocity = new Vector3(0.0f, 0.0f, 0.0f);
        _body.IsKinematic = true;
        Sound.Play(Sound.Vanish);
    }
}
