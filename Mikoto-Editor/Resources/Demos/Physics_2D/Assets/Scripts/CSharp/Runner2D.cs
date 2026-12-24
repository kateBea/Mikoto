using Mikoto;

/// <summary>A 2D platformer character on Box2D: a dynamic body with a capsule
/// collider and frozen rotation. A/D or the arrows run, Space jumps when a ray down finds
/// ground; the sprite plays "idle", "walk" or "jump" and faces its way.</summary>
[RequireComponent(typeof(Rigidbody))]
public sealed class Runner2D : Behaviour
{
    [Tooltip("Metres per second.")]
    public float Speed = 6.0f;

    [Tooltip("Upward speed a jump starts with, in metres per second.")]
    public float JumpSpeed = 11.0f;

    [Tooltip("How far below the feet still counts as standing.")]
    public float GroundDistance = 0.15f;

    [Tooltip("Below this height the runner starts over.")]
    public float FallLimit = -8.0f;

    // The ray starts inside the capsule, which Box2D's rays pass out of without a hit.
    private const float RayLift = 0.1f;

    private Rigidbody _body = null!;
    private SpriteRenderer? _sprite;
    private Vector3 _start;

    public bool IsGrounded { get; private set; }

    private void Start()
    {
        _body = GetComponent<Rigidbody>()!;
        _sprite = GetComponent<SpriteRenderer>();
        _start = Transform.Position;
        _body.FreezeRotation = true;
    }

    private void Update()
    {
        float input = (Input.GetKey(Key.D) || Input.GetKey(Key.RightArrow) ? 1.0f : 0.0f) - (Input.GetKey(Key.A) || Input.GetKey(Key.LeftArrow) ? 1.0f : 0.0f);
        IsGrounded = Physics.Raycast(Transform.Position + new Vector3(0.0f, RayLift, 0.0f), new Vector3(0.0f, -1.0f, 0.0f), out RaycastHit hit, RayLift + GroundDistance)
                     && hit.Actor != Actor;

        Vector3 velocity = _body.Velocity;
        velocity.X = input * Speed;

        if (IsGrounded && Input.GetKeyDown(Key.Space))
        {
            velocity.Y = JumpSpeed;
        }

        _body.Velocity = velocity;

        if (Transform.Position.Y < FallLimit)
        {
            Transform.Position = _start;
            _body.Velocity = new Vector3(0.0f, 0.0f, 0.0f);
        }

        if (_sprite is null)
        {
            return;
        }

        if (input != 0.0f)
        {
            _sprite.FlipX = input < 0.0f;
        }

        _sprite.Play(!IsGrounded ? "jump" : input != 0.0f ? "walk" : "idle");
    }
}
