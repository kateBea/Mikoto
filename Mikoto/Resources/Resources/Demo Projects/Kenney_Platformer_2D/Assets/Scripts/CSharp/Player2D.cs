using Mikoto;

/// <summary>The 2D platformer's hero on Box2D: a dynamic body with a capsule and frozen rotation.
/// Runs with acceleration, jumps higher while the button is held, stomps enemies, and loses a
/// life to spikes, enemies' sides and falls, coming back at the last checkpoint ( the start ).
/// Keyboard: A/D or arrows, Space or W to jump. Gamepad: left stick or D-pad, A to jump.</summary>
[RequireComponent(typeof(Rigidbody))]
public sealed class Player2D : Behaviour
{
    public float RunSpeed = 7.0f;

    [Tooltip("How fast the run speed is reached, per second.")]
    public float Acceleration = 12.0f;

    public float JumpSpeed = 12.0f;

    [Tooltip("Releasing jump early cuts the rise to this fraction ( variable jump height ).")]
    public float JumpCut = 0.45f;

    [Tooltip("Seconds after leaving a ledge a jump still works ( coyote time ).")]
    public float CoyoteSeconds = 0.1f;

    [Tooltip("Upward speed after stomping an enemy.")]
    public float StompBounce = 9.0f;

    public float FallLimit = -6.0f;

    [Tooltip("Seconds of blinking safety after a hit.")]
    public float SafeSeconds = 1.2f;

    private const float GroundProbe = 0.12f;
    private const float RayLift = 0.1f;
    private const float FootSpread = 0.28f;
    private const float StickDeadZone = 0.3f;
    private const float BlinkRate = 12.0f;

    private Rigidbody _body = null!;
    private SpriteRenderer _sprite = null!;
    private Vector3 _spawn;
    private float _sinceGrounded = float.MaxValue;
    private float _safe;
    private bool _jumping;

    public bool IsGrounded { get; private set; }

    private void Start()
    {
        _body = GetComponent<Rigidbody>()!;
        _sprite = GetComponent<SpriteRenderer>()!;
        _spawn = Transform.Position;
        _body.FreezeRotation = true;
    }

    private void Update()
    {
        if (LevelFlow.Current is { IsPlaying: false })
        {
            return;
        }

        float dt = Time.DeltaTime;
        IsGrounded = Probe(-FootSpread) || Probe(0.0f) || Probe(FootSpread);
        _sinceGrounded = IsGrounded ? 0.0f : _sinceGrounded + dt;

        float input = Horizontal();
        Vector3 velocity = _body.Velocity;
        velocity.X += (input * RunSpeed - velocity.X) * (1.0f - MathF.Exp(-Acceleration * dt));

        if (JumpPressed() && _sinceGrounded <= CoyoteSeconds)
        {
            velocity.Y = JumpSpeed;
            _sinceGrounded = float.MaxValue;
            _jumping = true;
            Sound.Play(Sound.Jump);
        }

        if (_jumping && !JumpHeld() && velocity.Y > 0.0f)
        {
            velocity.Y *= JumpCut;
            _jumping = false;
        }

        if (velocity.Y <= 0.0f)
        {
            _jumping = false;
        }

        _body.Velocity = velocity;

        if (input != 0.0f)
        {
            _sprite.FlipX = input < 0.0f;
        }

        _sprite.Play(!IsGrounded ? "jump" : MathF.Abs(velocity.X) > 0.5f ? "walk" : "idle");

        _safe = MathF.Max(0.0f, _safe - dt);
        _sprite.Color = new Color(1.0f, 1.0f, 1.0f, _safe > 0.0f && MathF.Sin(_safe * BlinkRate * MathF.PI) > 0.0f ? 0.35f : 1.0f);

        if (Transform.Position.Y < FallLimit)
        {
            Die();
        }
    }

    /// <summary>An enemy below was stomped: bounce off it.</summary>
    public void Bounce()
    {
        Vector3 velocity = _body.Velocity;
        velocity.Y = StompBounce;
        _body.Velocity = velocity;
        Sound.Play(Sound.Stomp);
    }

    /// <summary>A hit from spikes or an enemy's side; safe for a moment after.</summary>
    public void Hurt()
    {
        if (_safe > 0.0f)
        {
            return;
        }

        Die();
    }

    private void Die()
    {
        _safe = SafeSeconds;

        if (LevelFlow.Current?.LoseLife() ?? true)
        {
            Transform.Position = _spawn;
            _body.Velocity = new Vector3(0.0f, 0.0f, 0.0f);
        }
    }

    // A ray down from just inside the capsule's bottom ( Box2D's rays leave a shape they start in ).
    private bool Probe(float x)
    {
        Vector3 origin = Transform.Position + new Vector3(x, RayLift, 0.0f);
        return Physics.Raycast(origin, new Vector3(0.0f, -1.0f, 0.0f), out RaycastHit hit, RayLift + GroundProbe) && hit.Actor != Actor;
    }

    private static float Horizontal()
    {
        float keys = (Input.GetKey(Key.D) || Input.GetKey(Key.RightArrow) || Input.GetGamepadButton(GamepadButton.DpadRight) ? 1.0f : 0.0f)
                     - (Input.GetKey(Key.A) || Input.GetKey(Key.LeftArrow) || Input.GetGamepadButton(GamepadButton.DpadLeft) ? 1.0f : 0.0f);
        float stick = Input.GetGamepadAxis(GamepadAxis.LeftX);
        return keys != 0.0f ? keys : MathF.Abs(stick) > StickDeadZone ? MathF.Sign(stick) * MathF.Min(1.0f, MathF.Abs(stick)) : 0.0f;
    }

    private static bool JumpPressed() => Input.GetKeyDown(Key.Space) || Input.GetKeyDown(Key.W) || Input.GetKeyDown(Key.UpArrow) || Input.GetGamepadButtonDown(GamepadButton.South);

    private static bool JumpHeld() => Input.GetKey(Key.Space) || Input.GetKey(Key.W) || Input.GetKey(Key.UpArrow) || Input.GetGamepadButton(GamepadButton.South);
}
