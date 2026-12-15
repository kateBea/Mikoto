using Mikoto;

/// <summary>The 3D platformer's hero: a character controller with camera-relative running,
/// sprinting and jumping, Kenney's clips ( idle, walk, sprint, jump, fall ), an orbit camera
/// that stays out of walls and spring bounces. Moving platforms carry it by themselves: the
/// character controller inherits the velocity of the kinematic body it stands on.
/// Keyboard: WASD or arrows, Shift sprints, Space jumps, the right mouse button orbits.
/// Gamepad: left stick, right stick orbits, A jumps, X sprints.</summary>
[RequireComponent(typeof(CharacterController))]
public sealed class Player3D : Behaviour
{
    public string VisualName = "Player visual";
    public string CameraName = "Camera";

    public float WalkSpeed = 3.0f;
    public float SprintSpeed = 5.5f;
    public float JumpSpeed = 5.5f;
    public float FallLimit = -6.0f;

    [Tooltip("Seconds of blinking safety after a hit.")]
    public float SafeSeconds = 1.5f;

    [Header("Camera")]
    public float Distance = 6.5f;
    public float Pitch = -22.0f;
    public float Yaw = 0.0f;

    private const float FocusHeight = 1.0f;
    private const float SpeedResponse = 10.0f;
    private const float TurnResponse = 14.0f;
    private const float FollowResponse = 10.0f;
    private const float CrossFadeSeconds = 0.18f;
    private const float StickDeadZone = 0.2f;
    private const float YawPerPixel = 0.16f;
    private const float PitchPerPixel = 0.12f;
    private const float StickDegreesPerSecond = 140.0f;
    private const float PitchMin = -70.0f;
    private const float PitchMax = 10.0f;
    private const float WallMargin = 0.2f;
    private const float BlinkRate = 10.0f;

    public static Player3D? Instance { get; private set; }

    public bool IsGrounded => _character.IsGrounded;

    private CharacterController _character = null!;
    private Animator _animator = null!;
    private Transform _visual = null!;
    private Transform _camera = null!;
    private Vector3 _spawn;
    private Vector3 _focus;
    private float _speed;
    private float _bounce;
    private float _safe;
    private float _lastHeight;
    private string _clip = string.Empty;

    private void Awake() => Instance = this;

    private void OnDestroy()
    {
        if (Instance == this)
        {
            Instance = null;
        }
    }

    private void Start()
    {
        _character = GetComponent<CharacterController>()!;
        Actor visual = Transform.Find(VisualName)?.Actor ?? throw new InvalidOperationException($"{VisualName} is missing.");
        _visual = visual.Transform;
        _animator = visual.GetComponent<Animator>() ?? throw new InvalidOperationException($"{VisualName} has no Animator.");
        _camera = (Actor.Find(CameraName) ?? throw new InvalidOperationException($"{CameraName} is missing.")).Transform;
        _spawn = Transform.Position;
        _focus = _spawn + Vector3.Up * FocusHeight;
        SetClip("idle");
    }

    private void Update()
    {
        if (LevelFlow.Current is { IsPlaying: false })
        {
            return;
        }

        float dt = Mathf.Clamp(Time.DeltaTime, 0.0f, 0.05f);
        OrbitInput(dt);

        float yaw = Yaw * Mathf.Deg2Rad;
        Vector3 forward = new(-MathF.Sin(yaw), 0, -MathF.Cos(yaw));
        Vector3 right = new(MathF.Cos(yaw), 0, -MathF.Sin(yaw));
        Vector2 move = MoveInput();
        Vector3 direction = right * move.X + forward * move.Y;
        bool moving = direction.Magnitude > 0.05f;
        bool sprinting = Input.GetKey(Key.LeftShift) || Input.GetGamepadButton(GamepadButton.West);
        float target = moving ? (sprinting ? SprintSpeed : WalkSpeed) * MathF.Min(1.0f, direction.Magnitude) : 0.0f;
        _speed += (target - _speed) * (1.0f - MathF.Exp(-SpeedResponse * dt));

        if (moving)
        {
            direction = direction.Normalized;
            float targetYaw = MathF.Atan2(direction.X, direction.Z) * Mathf.Rad2Deg;
            Vector3 angles = Transform.LocalEulerAngles;
            angles.Y += Mathf.DeltaAngle(angles.Y, targetYaw) * (1.0f - MathF.Exp(-TurnResponse * dt));
            Transform.LocalEulerAngles = angles;
        }

        bool grounded = _character.IsGrounded;
        float jump = 0.0f;

        if (_bounce > 0.0f)
        {
            jump = _bounce;
            _bounce = 0.0f;
        }
        else if (grounded && (Input.GetKeyDown(Key.Space) || Input.GetGamepadButtonDown(GamepadButton.South)))
        {
            jump = JumpSpeed;
            Sound.Play(Sound.Jump);
        }

        _character.Move(moving ? direction * _speed : Vector3.Zero, jump);

        // Rising or falling, from the height the controller moved since the last frame.
        float height = Transform.Position.Y;
        bool rising = height > _lastHeight;
        _lastHeight = height;
        string clip = !grounded ? (rising ? "jump" : "fall") : !moving ? "idle" : sprinting ? "sprint" : "walk";
        SetClip(clip);

        _safe = MathF.Max(0.0f, _safe - dt);
        _visual.LocalScale = _safe > 0.0f && MathF.Sin(_safe * BlinkRate * MathF.PI) > 0.0f ? Vector3.Zero : Vector3.One;

        if (Transform.Position.Y < FallLimit)
        {
            Die();
        }
    }

    private void LateUpdate()
    {
        // Unscaled, so the camera still settles behind a pause menu.
        float dt = Mathf.Clamp(Time.UnscaledDeltaTime, 0.0f, 0.05f);
        _focus += (Transform.Position + Vector3.Up * FocusHeight - _focus) * (1.0f - MathF.Exp(-FollowResponse * dt));

        float yaw = Yaw * Mathf.Deg2Rad;
        float pitch = Pitch * Mathf.Deg2Rad;
        Vector3 offset = new Vector3(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch)) * Distance;

        // Walls shorten the orbit without turning it.
        if (Physics.RaycastStatic(_focus, offset.Normalized, out RaycastHit hit, Distance))
        {
            offset = offset.Normalized * MathF.Max(0.5f, hit.Distance - WallMargin);
        }

        _camera.Position = _focus + offset;
        _camera.LocalEulerAngles = new Vector3(Pitch, Yaw, 0);
    }

    /// <summary>A spring launches the player at the next physics step.</summary>
    public void Bounce(float speed)
    {
        _bounce = speed;
        Sound.Play(Sound.JumpHigh);
    }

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
            _speed = 0.0f;
        }
    }


    private void OrbitInput(float dt)
    {
        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            Vector2 delta = Input.MouseDelta;
            Yaw -= delta.X * YawPerPixel;
            Pitch -= delta.Y * PitchPerPixel;
        }

        float stickX = Input.GetGamepadAxis(GamepadAxis.RightX);
        float stickY = Input.GetGamepadAxis(GamepadAxis.RightY);
        Yaw -= (MathF.Abs(stickX) > StickDeadZone ? stickX : 0.0f) * StickDegreesPerSecond * dt;
        Pitch += (MathF.Abs(stickY) > StickDeadZone ? stickY : 0.0f) * StickDegreesPerSecond * dt;
        Pitch = Mathf.Clamp(Pitch, PitchMin, PitchMax);
        Yaw = Mathf.Repeat(Yaw + 180.0f, 360.0f) - 180.0f;
    }

    private static Vector2 MoveInput()
    {
        float x = (Input.GetKey(Key.D) || Input.GetKey(Key.RightArrow) ? 1.0f : 0.0f) - (Input.GetKey(Key.A) || Input.GetKey(Key.LeftArrow) ? 1.0f : 0.0f);
        float y = (Input.GetKey(Key.W) || Input.GetKey(Key.UpArrow) ? 1.0f : 0.0f) - (Input.GetKey(Key.S) || Input.GetKey(Key.DownArrow) ? 1.0f : 0.0f);
        Vector2 stick = new(Input.GetGamepadAxis(GamepadAxis.LeftX), Input.GetGamepadAxis(GamepadAxis.LeftY));

        if (x == 0.0f && y == 0.0f && stick.Magnitude > StickDeadZone)
        {
            return stick;
        }

        return new Vector2(x, y);
    }

    private void SetClip(string clip)
    {
        if (_clip == clip)
        {
            return;
        }

        _animator.CrossFade(clip, CrossFadeSeconds);
        _clip = clip;
    }
}
