//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

using Mikoto;

/// <summary>
/// A third-person character: camera-relative walking and running, jumps, clip crossfades and
/// ground-aware foot IK, with an orbit camera that stays out of walls. Several characters can
/// share one camera; Tab hands control to the next one. A camera with a Spring arm component is
/// framed by the arm instead: the character steers it and walks relative to its view.
/// </summary>
/// <remarks>WASD or the left stick moves, Shift or a pressed left stick runs, Space or South jumps, the right mouse button or
/// the right stick orbits, the wheel zooms, FootIkKey toggles foot IK and R puts the character back where it started. The camera settings
/// ( rotation and zoom speed, shoulder and height offsets, wall collision, field of view ) can be
/// changed live in Play; with a Spring arm, the arm's own settings apply in their place.</remarks>
[RequireComponent(typeof(CharacterController))]
public sealed class ThirdPersonPlayer : Behaviour, IDemoVisitor
{
    // The character's head height above its feet: where the camera looks.
    private const float FocusHeight = 1.15f;

    // Frame steps above this are clamped, so a hitch does not fling the character.
    private const float MaxStep = 0.05f;

    // Exponential responses ( per second ) of speed and turning.
    private const float SpeedResponse = 12.0f;
    private const float TurnResponse = 14.0f;

    // How long the authored jump clip plays, and how long takeoff may take before a jump that
    // never left the ground ends.
    private const float JumpClipSeconds = 0.98f;
    private const float TakeoffSeconds = 0.25f;

    private const float CrossFadeSeconds = 0.22f;
    private const float FallLimit = -5.0f;
    private const float MoveThreshold = 0.01f;
    private const float HalfTurn = 180.0f;

    // A stick all the way out turns the camera as fast as a mouse that moves this many pixels in a second.
    internal const float StickPixels = 900.0f;

    [Header("Scene")]
    [Tooltip("The child or scene actor with the character's Animator.")]
    public string VisualName = "Player visual";

    [Tooltip("The camera actor this character orbits.")]
    public string CameraName = "Orbit camera";

    [Header("Movement")]
    public float WalkSpeed = 1.65f;
    public float RunSpeed = 4.3f;
    public float JumpSpeed = 4.3f;

    [Header("Camera ( unused when the camera has a Spring arm )")]
    [Range(-80f, 80f)]
    public float Pitch = -20.0f;
    public float Distance = 5.5f;
    public float MinDistance = 2.0f;
    public float MaxDistance = 10.0f;

    [Tooltip("Multiplies how fast the right mouse button turns the camera.")]
    [Range(0.1f, 3f)]
    public float RotationSpeed = 1.0f;

    [Tooltip("Metres the camera sits right of the character ( negative: left ), over its shoulder.")]
    [Range(-1.5f, 1.5f)]
    public float HorizontalPosition = 0.0f;

    [Tooltip("Metres the camera's pivot sits above the head when zoomed all the way in.")]
    [Range(-1f, 2f)]
    public float VerticalPositionNear = 0.0f;

    [Tooltip("Metres the camera's pivot sits above the head when zoomed all the way out.")]
    [Range(-1f, 2f)]
    public float VerticalPositionFar = 0.0f;

    [Tooltip("How readily walls push the camera in: 0 ignores them, 1 keeps it furthest from every surface.")]
    [Range(0f, 1f)]
    public float CollisionSensitivity = 0.5f;

    [Tooltip("Multiplies how far each wheel notch zooms.")]
    [Range(0.1f, 3f)]
    public float ZoomSensitivity = 1.0f;

    [Tooltip("The camera's vertical field of view in degrees; 0 starts from the camera's own.")]
    [Range(0f, 120f)]
    public float FieldOfView;

    [Header("Controls")]
    public Key FootIkKey = Key.F;

    [Tooltip("With several characters on one camera, the one controlled first.")]
    public bool StartControlled;

    [Tooltip("With several characters on one camera, the order Tab cycles through them.")]
    public int SelectionOrder;

    private static readonly Dictionary<Actor, CharacterSelection> Selections = [];

    private CharacterSelection? _selection;
    private Actor _camera = null!;
    private Camera? _lens;
    private SpringArm? _arm;
    private CharacterController _character = null!;
    private Animator _animator = null!;
    private FootPlacement _feet = null!;
    private Vector3 _spawn;
    private bool _jumping;
    private bool _leftGround;
    private float _jumpElapsed;
    private bool _footIkEnabled = true;
    private float _speed;
    private string _clip = string.Empty;

    internal ulong Id => Actor.Reference.Actor;

    public Vector3 Position => Transform.Position;

    public IReadOnlyList<DemoKey> Keys { get; } =
    [
        new("WASD", "Walk"), new("Shift", "Run"), new("Space", "Jump"), new("Right mouse", "Look around"), new("Wheel", "Zoom"), new("R", "Start again"),
    ];

    public void Visit(Vector3 position, Vector3 target)
    {
        Transform.LocalPosition = position;
        _jumping = false;
        _leftGround = false;
        _speed = 0;

        // The camera looks along -Z at yaw 0, the character faces +Z.
        Vector3 direction = target - position;
        float yaw = MathF.Atan2(-direction.X, -direction.Z) * Mathf.Rad2Deg;
        Transform.LocalEulerAngles = new Vector3(0, yaw + HalfTurn, 0);

        if (_arm is not null)
        {
            _arm.Yaw = yaw;
        }
        else
        {
            _selection!.Camera.TurnTo(yaw);
        }
    }

    private void Awake()
    {
        _character = GetComponent<CharacterController>()!;
        Actor visual = Transform.Find(VisualName)?.Actor ?? Actor.Find(VisualName) ?? throw new InvalidOperationException($"{VisualName} is missing.");
        _animator = visual.GetComponent<Animator>() ?? throw new InvalidOperationException($"{VisualName} has no Animator.");
        _camera = Actor.Find(CameraName) ?? throw new InvalidOperationException($"{CameraName} is missing.");
        _lens = _camera.GetComponent<Camera>();
        _arm = _camera.GetComponent<SpringArm>();

        // Unset, the field of view starts from what the scene's camera has.
        if (_lens is not null && FieldOfView <= 0)
        {
            FieldOfView = _lens.FieldOfView;
        }
        _feet = new FootPlacement(Transform, visual.Transform!, _animator);
        _spawn = Transform.LocalPosition;
        SetClip("Idle");

        // One selection per camera; OnDestroy lets go of it when Play ends.
        if (!Selections.TryGetValue(_camera, out _selection))
        {
            _selection = new CharacterSelection(new OrbitCamera(_camera.Transform!, Pitch, Distance, MinDistance, MaxDistance));
            Selections.Add(_camera, _selection);
        }

        _selection.Register(this);
    }

    private void OnDestroy()
    {
        if (_selection is null)
        {
            return;
        }

        _selection.Unregister(this);
        DemoVisitor.Leave(this);

        if (_selection.IsEmpty)
        {
            Selections.Remove(_camera);
        }

        _selection = null;
    }

    private void Update()
    {
        float dt = Mathf.Clamp(Time.DeltaTime, 0.0f, MaxStep);
        _selection!.UpdateInput();

        if (!_selection.IsControlled(this))
        {
            _speed = 0;
            _jumping = false;
            _leftGround = false;
            _character.Move(Vector3.Zero);
            bool restingGrounded = _character.IsGrounded;
            SetClip(restingGrounded ? "Idle" : "Jump");
            _feet.Update(dt, _footIkEnabled && restingGrounded);
            return;
        }

        DemoVisitor.Current = this;

        float yaw = (_arm is not null ? SteerArm(_arm) : SteerOrbit()) * Mathf.Deg2Rad;
        Vector3 forward = new(-MathF.Sin(yaw), 0, -MathF.Cos(yaw));
        Vector3 right = new(MathF.Cos(yaw), 0, -MathF.Sin(yaw));
        Vector3 direction = right * DemoInput.Move.X + forward * DemoInput.Move.Y;
        bool moving = direction.Magnitude > MoveThreshold;
        bool running = Input.GetKey(Key.LeftShift) || Input.GetGamepadButton(GamepadButton.LeftStick);
        float targetSpeed = moving ? (running ? RunSpeed : WalkSpeed) : 0;
        _speed += (targetSpeed - _speed) * (1.0f - MathF.Exp(-SpeedResponse * dt));

        // An aiming arm keeps the character facing where the camera looks ( yaw + 180: the
        // character's front is +Z, the camera's -Z ); otherwise it turns to where it walks.
        bool aiming = _arm is not null && _arm.Aiming;

        if (moving)
        {
            direction = direction.Normalized;
        }

        if (moving || aiming)
        {
            float targetYaw = aiming ? yaw * Mathf.Rad2Deg + HalfTurn : MathF.Atan2(direction.X, direction.Z) * Mathf.Rad2Deg;
            Vector3 angles = Transform.LocalEulerAngles;
            angles.Y += Mathf.DeltaAngle(angles.Y, targetYaw) * (1.0f - MathF.Exp(-TurnResponse * dt));
            Transform.LocalEulerAngles = angles;
        }

        bool grounded = _character.IsGrounded;
        bool beginJump = (Input.GetKeyDown(Key.Space) || Input.GetGamepadButtonDown(GamepadButton.South)) && grounded && !_jumping;

        if (beginJump)
        {
            _jumping = true;
            _leftGround = false;
            _jumpElapsed = 0;
        }

        _character.Move(moving ? direction * _speed : Vector3.Zero, beginJump ? JumpSpeed : 0);

        if (_jumping)
        {
            _jumpElapsed += dt;
            _leftGround |= !grounded;

            // IsGrounded still describes the previous physics step at takeoff: wait for flight
            // before accepting a landing, and end a jump that never left the ground.
            bool landed = _leftGround && grounded;
            bool takeoffBlocked = !_leftGround && _jumpElapsed > TakeoffSeconds;

            if (landed || takeoffBlocked)
            {
                _jumping = false;
            }
        }

        string locomotion = !moving ? "Idle" : running ? "Running" : "Walking";
        SetClip(_jumping && _jumpElapsed < JumpClipSeconds ? "Jump" : locomotion);

        if (Input.GetKeyDown(FootIkKey))
        {
            _footIkEnabled = !_footIkEnabled;
        }

        if (Input.GetKey(Key.R) || Transform.LocalPosition.Y < FallLimit)
        {
            Transform.LocalPosition = _spawn;
            _jumping = false;
            _leftGround = false;
            _speed = 0;
        }

        _feet.Update(dt, _footIkEnabled && grounded && !_jumping);
    }

    // The camera follows after animation and physics have moved the character. A spring arm moves
    // its camera itself, after every late update.
    private void LateUpdate()
    {
        if (_arm is null && _selection is not null && _selection.IsControlled(this))
        {
            _selection.Camera.Update(Transform.LocalPosition + Vector3.Up * FocusHeight, Mathf.Clamp(Time.DeltaTime, 0.0f, MaxStep));

            if (_lens is not null && FieldOfView > 0 && _lens.FieldOfView != FieldOfView)
            {
                _lens.FieldOfView = FieldOfView;
            }
        }
    }

    // The orbit camera: follows this character, takes the live settings and the mouse; returns its
    // yaw in degrees.
    private float SteerOrbit()
    {
        OrbitCamera orbit = _selection!.Camera;
        orbit.SetTarget(Id, Transform.LocalPosition + Vector3.Up * FocusHeight);
        orbit.Settings = new OrbitSettings(RotationSpeed, ZoomSensitivity, HorizontalPosition, VerticalPositionNear, VerticalPositionFar, CollisionSensitivity);
        orbit.UpdateInput();
        return orbit.Yaw;
    }

    // The spring arm: points it at this character ( Tab moves it to the next one ), turns it with
    // the right mouse button and zooms it with the wheel; returns its yaw in degrees.
    private float SteerArm(SpringArm arm)
    {
        if (arm.Target?.Reference.Actor != Id)
        {
            arm.Target = Actor;
        }

        if (Input.IsPointerOver)
        {
            // Mouse deltas are per frame already: no time scaling.
            if (Input.GetMouseButton(MouseButton.Right))
            {
                arm.Orbit(Input.MouseDelta);
            }

            arm.Zoom(Input.MouseScrollDelta.Y);
        }

        arm.Orbit(DemoInput.Look * (StickPixels * Time.UnscaledDeltaTime));

        return arm.Yaw;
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

/// <summary>Physics.RaycastStatic with the ray's length in its direction, as the demos use it.</summary>
internal static class LevelProbe
{
    internal static bool Cast(Vector3 origin, Vector3 ray, out RaycastHit hit)
    {
        float length = ray.Magnitude;
        hit = default;
        return length > Mathf.Epsilon && Physics.RaycastStatic(origin, ray / length, out hit, length);
    }
}

/// <summary>The controlled character's camera settings ( ThirdPersonPlayer's Camera fields ).</summary>
internal readonly record struct OrbitSettings(float RotationSpeed, float ZoomSensitivity, float HorizontalPosition,
    float VerticalPositionNear, float VerticalPositionFar, float CollisionSensitivity);

/// <summary>One orbit and focus blend for every character sharing a camera; switching characters
/// eases the focus over to the new one.</summary>
internal sealed class OrbitCamera
{
    private const float SwitchSeconds = 0.75f;
    private const float FollowResponse = 16.0f;
    private const float YawPerPixel = 0.16f;
    private const float PitchPerPixel = 0.12f;
    private const float PitchLimit = 80.0f;
    private const float ZoomPerNotch = 0.5f;

    // The camera stays in front of a wall it would pass through by a margin that grows with the
    // collision sensitivity, and no nearer the focus than NearestDistance.
    private const float MinWallMargin = 0.05f;
    private const float MaxWallMargin = 0.4f;
    private const float NearestDistance = 0.25f;

    private readonly Transform _camera;
    private readonly float _minDistance;
    private readonly float _maxDistance;
    private ulong? _target;
    private Vector3 _focus;
    private Vector3 _switchStart;
    private bool _switching;
    private float _switchElapsed;
    private float _pitch;
    private float _distance;

    internal OrbitCamera(Transform camera, float pitch, float distance, float minDistance, float maxDistance)
    {
        _camera = camera;
        _pitch = pitch;
        _distance = distance;
        _minDistance = minDistance;
        _maxDistance = maxDistance;
    }

    internal float Yaw { get; private set; }

    internal OrbitSettings Settings { get; set; } = new(1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.5f);

    internal void SetTarget(ulong actor, Vector3 focus)
    {
        if (_target == actor)
        {
            return;
        }

        // Start from the focus on screen, even mid-switch; angles and zoom stay the camera's.
        _switching = _target.HasValue;
        _switchStart = _focus;
        _switchElapsed = 0;
        _target = actor;

        if (!_switching)
        {
            _focus = focus;
        }
    }

    internal void TurnTo(float yaw) => Yaw = Mathf.Repeat(yaw + 180.0f, 360.0f) - 180.0f;

    internal void UpdateInput()
    {
        Vector2 delta = DemoInput.Look * (ThirdPersonPlayer.StickPixels * Time.UnscaledDeltaTime);

        // Mouse deltas are per frame already: no time scaling.
        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            delta += Input.MouseDelta;
        }

        TurnTo(Yaw - delta.X * YawPerPixel * Settings.RotationSpeed);
        _pitch = Mathf.Clamp(_pitch - delta.Y * PitchPerPixel * Settings.RotationSpeed, -PitchLimit, PitchLimit);

        if (!Input.IsPointerOver)
        {
            return;
        }

        _distance = Mathf.Clamp(_distance - Input.MouseScrollDelta.Y * ZoomPerNotch * Settings.ZoomSensitivity, _minDistance, _maxDistance);
    }

    internal void Update(Vector3 targetFocus, float dt)
    {
        if (_switching)
        {
            // A smoothstep over time eases in and out, sampling the new focus each frame.
            _switchElapsed = MathF.Min(_switchElapsed + dt, SwitchSeconds);
            float blend = Mathf.SmoothStep(0.0f, 1.0f, _switchElapsed / SwitchSeconds);
            _focus = Vector3.LerpUnclamped(_switchStart, targetFocus, blend);
            _switching = _switchElapsed < SwitchSeconds;
        }
        else
        {
            _focus += (targetFocus - _focus) * (1.0f - MathF.Exp(-FollowResponse * dt));
        }

        float yaw = Yaw * Mathf.Deg2Rad;
        float pitch = _pitch * Mathf.Deg2Rad;
        Vector3 direction = new(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch));
        Vector3 offset = direction * _distance;

        // The pivot: beside the focus ( over the shoulder ) and above it, by a height that follows
        // the zoom from the near setting to the far one.
        float zoom = Mathf.InverseLerp(_minDistance, _maxDistance, _distance);
        Vector3 right = new(MathF.Cos(yaw), 0, -MathF.Sin(yaw));
        Vector3 shift = right * Settings.HorizontalPosition + Vector3.Up * Mathf.Lerp(Settings.VerticalPositionNear, Settings.VerticalPositionFar, zoom);
        Vector3 pivot = _focus + shift;

        // Walls shorten the shoulder shift, then the orbit, without turning it. At 0 sensitivity
        // the camera passes through them.
        if (Settings.CollisionSensitivity > 0)
        {
            float margin = Mathf.Lerp(MinWallMargin, MaxWallMargin, Settings.CollisionSensitivity);

            if (LevelProbe.Cast(_focus, shift, out RaycastHit side))
            {
                pivot = _focus + shift.Normalized * MathF.Max(0.0f, side.Distance - margin);
            }

            if (LevelProbe.Cast(pivot, offset, out RaycastHit hit))
            {
                offset = direction * MathF.Max(NearestDistance, hit.Distance - margin);
            }
        }

        _camera.LocalPosition = pivot + offset;
        _camera.LocalEulerAngles = new Vector3(_pitch, Yaw, 0);
    }
}

/// <summary>The characters sharing a camera, and which of them Tab gives control to.</summary>
internal sealed class CharacterSelection(OrbitCamera camera)
{
    private readonly List<ThirdPersonPlayer> _characters = [];
    private ThirdPersonPlayer? _controlled;
    private uint _switchFrame = uint.MaxValue;

    internal OrbitCamera Camera { get; } = camera;

    internal bool IsEmpty => _characters.Count == 0;

    internal bool IsControlled(ThirdPersonPlayer character) => ReferenceEquals(_controlled, character);

    internal void Register(ThirdPersonPlayer character)
    {
        _characters.Add(character);
        _characters.Sort((left, right) =>
        {
            int order = left.SelectionOrder.CompareTo(right.SelectionOrder);
            return order != 0 ? order : left.Id.CompareTo(right.Id);
        });

        if (_controlled is null || character.StartControlled)
        {
            _controlled = character;
        }
    }

    internal void Unregister(ThirdPersonPlayer character)
    {
        int index = _characters.IndexOf(character);

        if (index < 0)
        {
            return;
        }

        _characters.RemoveAt(index);

        if (ReferenceEquals(_controlled, character))
        {
            _controlled = _characters.Count == 0 ? null : _characters[index % _characters.Count];
        }
    }

    // Every character calls this each frame; only the first call of a frame can switch.
    internal void UpdateInput()
    {
        if (!Input.GetKeyDown(Key.Tab) || _switchFrame == Time.FrameCount || _characters.Count == 0)
        {
            return;
        }

        _switchFrame = Time.FrameCount;
        int index = _controlled is null ? -1 : _characters.IndexOf(_controlled);
        _controlled = _characters[(index + 1) % _characters.Count];
    }
}

/// <summary>
/// Foot IK targets for a walking character: each foot finds the ground under it and the native
/// two-bone and aim solvers bend the leg and tilt the foot onto it. On flat ground the
/// animation plays untouched.
/// </summary>
/// <remarks>Joint names are Mixamo's Xbot ( the demos' character ).</remarks>
internal sealed class FootPlacement
{
    private const float PlantedToeOutDegrees = 6.0f;
    private const float KneeOutDegrees = 12.0f;

    // Ground under the actor counts as its support within this height; feet look for ground
    // from this far above them, this far down, and no steeper than this ( the normal's Y ).
    private const float SupportTolerance = 0.08f;
    private const float ProbeAbove = 0.45f;
    private const float ProbeLength = 1.1f;
    private const float MinGroundNormalY = 0.6f;

    // The heel probe sits this far behind the ankle.
    private const float HeelOffset = 0.055f;

    // Steps a foot may reach down or up to, and how far the pelvis may drop for it.
    private const float MaxStepDown = 0.45f;
    private const float MaxStepUp = 0.35f;
    private const float MaxPelvisDrop = 0.22f;

    // A foot is planted below this lift and swinging above it plus the swing band.
    private const float SwingStart = 0.025f;
    private const float SwingBand = 0.125f;

    // IK fades in between these amounts of terrain offset, so flat ground adds exactly nothing.
    private const float InfluenceStart = 0.004f;
    private const float InfluenceBand = 0.025f;

    private const float PelvisResponse = 14.0f;
    private const float ClearanceResponse = 20.0f;
    private const float WeightResponse = 18.0f;
    private const float AimDistance = 10.0f;

    private readonly Transform _actor;
    private readonly Transform _visual;
    private readonly Animator _animator;
    private readonly Vector3 _visualOrigin;
    private readonly int[] _hips = new int[2];
    private readonly int[] _knees = new int[2];
    private readonly int[] _ankles = new int[2];
    private readonly int[] _toes = new int[2];
    private readonly float[] _weights = new float[2];
    private readonly float[] _contacts = new float[2];
    private readonly float[] _terrainOffsets = new float[2];
    private readonly Vector3[] _feet = new Vector3[2];
    private readonly Vector3[] _normals = new Vector3[2];

    // Each ankle's height above the actor in the idle pose.
    private readonly float[] _idleHeights = [0.05574059f, 0.05318388f];
    private float _pelvisOffset;
    private float _clearanceOffset;

    internal FootPlacement(Transform actor, Transform visual, Animator animator)
    {
        _actor = actor;
        _visual = visual;
        _animator = animator;
        Vector3 origin = visual.LocalPosition;
        _visualOrigin = new Vector3(origin.X, 0, origin.Z);
        visual.LocalPosition = _visualOrigin;

        string[] sides = ["Left", "Right"];
        string[] hipSuffix = ["_058", "_062"];
        string[] kneeSuffix = ["_059", "_063"];
        string[] footSuffix = ["_00", "_064"];
        string[] toeSuffix = ["_060", "_065"];

        for (int i = 0; i < 2; ++i)
        {
            _hips[i] = animator.FindJoint("mixamorig:" + sides[i] + "UpLeg" + hipSuffix[i]);
            _knees[i] = animator.FindJoint("mixamorig:" + sides[i] + "Leg" + kneeSuffix[i]);
            _ankles[i] = animator.FindJoint("mixamorig:" + sides[i] + "Foot" + footSuffix[i]);
            _toes[i] = animator.FindJoint("mixamorig:" + sides[i] + "ToeBase" + toeSuffix[i]);

            if (_hips[i] < 0 || _knees[i] < 0 || _ankles[i] < 0 || _toes[i] < 0)
            {
                throw new InvalidOperationException("The Xbot foot chain is not in the imported skeleton.");
            }

            // Clear what an earlier instance left in these slots: a reload starts from the animation.
            animator.SetTwoBoneIK(i, _hips[i], _knees[i], _ankles[i], Vector3.Zero, Vector3.Up, 0);
            animator.SetAimIK(i, _ankles[i], Vector3.Zero, Vector3.Up, Vector3.Forward, Vector3.Up, 0);
            animator.SetAimIK(i + 2, _toes[i], Vector3.Zero, Vector3.Up, Vector3.Forward, Vector3.Up, 0);
        }
    }

    internal void Update(float dt, bool enabled)
    {
        Vector3 up = Vector3.Up;
        float yaw = _actor.LocalEulerAngles.Y * Mathf.Deg2Rad;
        Vector3 heading = new(MathF.Sin(yaw), 0, MathF.Cos(yaw));
        Vector3 actorPosition = _actor.LocalPosition;
        float support = actorPosition.Y;

        // Feet compare with the actor's support, not a fixed ankle height, so the character's
        // collision padding does not wake IK on a flat floor.
        if (enabled && LevelProbe.Cast(actorPosition + up * 0.15f, up * -0.4f, out RaycastHit actorHit) &&
            actorHit.Normal.Y > MinGroundNormalY && MathF.Abs(actorHit.Point.Y - actorPosition.Y) < SupportTolerance)
        {
            support = actorHit.Point.Y;
        }

        float desiredClearance = enabled ? Mathf.Clamp(support - actorPosition.Y, -SupportTolerance, SupportTolerance) : 0;
        float amount = 0;
        float desiredPelvis = 0;

        for (int i = 0; i < 2; ++i)
        {
            Vector3 foot = _animator.GetJointPosition(_ankles[i]);
            Vector3 toe = _animator.GetJointPosition(_toes[i]);
            Vector3 toeDirection = toe - foot;
            Vector3 forward = new(toeDirection.X, 0, toeDirection.Z);
            forward = forward.Magnitude > 0.001f ? forward.Normalized : heading;
            foot -= up * (_pelvisOffset + _clearanceOffset);
            _feet[i] = foot;
            _normals[i] = up;
            _contacts[i] = 0;
            _terrainOffsets[i] = 0;

            if (enabled && ProbeSupport(foot, forward, out float floor, out Vector3 normal))
            {
                float offset = floor - support;

                if (offset >= -MaxStepDown && offset <= MaxStepUp)
                {
                    // Smoothstep from planted to swinging by the foot's lift.
                    float lift = foot.Y - actorPosition.Y - _idleHeights[i];
                    float swing = Mathf.Clamp01((lift - SwingStart) / SwingBand);
                    float contact = 1.0f - swing * swing * (3.0f - 2.0f * swing);
                    _contacts[i] = contact;
                    _terrainOffsets[i] = offset;
                    _normals[i] = normal;
                    amount = MathF.Max(amount, MathF.Abs(offset) * contact);
                    amount = MathF.Max(amount, (1.0f - normal.Y) * contact);
                    desiredPelvis = MathF.Min(desiredPelvis, MathF.Min(0, offset) * contact);
                }
            }
        }

        desiredPelvis = Mathf.Clamp(desiredPelvis, -MaxPelvisDrop, 0);
        _pelvisOffset += (desiredPelvis - _pelvisOffset) * (1.0f - MathF.Exp(-PelvisResponse * dt));

        if (MathF.Abs(_pelvisOffset) < 0.0001f)
        {
            _pelvisOffset = 0;
        }

        // The capsule's padding is one translation of the visual; no joint moves for it.
        _clearanceOffset += (desiredClearance - _clearanceOffset) * (1.0f - MathF.Exp(-ClearanceResponse * dt));
        _visual.LocalPosition = _visualOrigin + up * (_pelvisOffset + _clearanceOffset);

        float influence = enabled ? Mathf.Clamp01((MathF.Max(amount, MathF.Abs(_pelvisOffset)) - InfluenceStart) / InfluenceBand) : 0;
        float blend = 1.0f - MathF.Exp(-WeightResponse * dt);
        Vector3 actorLeft = Vector3.Cross(up, heading);
        float kneeAngle = KneeOutDegrees * Mathf.Deg2Rad;

        for (int i = 0; i < 2; ++i)
        {
            _weights[i] += (_contacts[i] * influence - _weights[i]) * blend;

            if (_weights[i] < 0.0001f)
            {
                _weights[i] = 0;
            }

            float weight = _weights[i];
            Vector3 normal = _normals[i];
            Vector3 target = _feet[i] + up * (_terrainOffsets[i] + _clearanceOffset);
            Vector3 posedFoot = _feet[i] + up * (_pelvisOffset + _clearanceOffset);
            Vector3 solvedFoot = posedFoot + (target - posedFoot) * weight;

            // The knees bend out, mirrored about the heading; both Xbot knees hinge about local -X.
            float side = i == 0 ? 1.0f : -1.0f;
            Vector3 kneePole = heading * MathF.Cos(kneeAngle) + actorLeft * (side * MathF.Sin(kneeAngle));
            _animator.SetTwoBoneIK(i, _hips[i], _knees[i], _ankles[i], target, kneePole, weight, middleAxis: new Vector3(-1, 0, 0));

            // The sole turns about the tread's normal, so it stays flush on a slope; Xbot faces +Z.
            Vector3 tangent = Vector3.ProjectOnPlane(heading, normal).Normalized;
            Vector3 left = Vector3.Cross(normal, tangent);
            float angle = side * PlantedToeOutDegrees * Mathf.Deg2Rad;
            Vector3 footHeading = tangent * MathF.Cos(angle) + left * MathF.Sin(angle);

            // A distant aim point keeps small height errors from pitching the foot.
            _animator.SetAimIK(i, _ankles[i], solvedFoot + footHeading * AimDistance, normal, Vector3.Forward, up, weight);
        }
    }

    // The highest ground under the ankle or the heel ( a toe over a riser must not lift the
    // foot onto the next tread before it steps there ).
    private static bool ProbeSupport(Vector3 ankle, Vector3 forward, out float height, out Vector3 normal)
    {
        bool found = false;
        height = float.NegativeInfinity;
        normal = Vector3.Up;

        for (int probe = 0; probe < 2; ++probe)
        {
            Vector3 origin = ankle - forward * (probe == 0 ? 0 : HeelOffset) + Vector3.Up * ProbeAbove;

            if (!LevelProbe.Cast(origin, Vector3.Down * ProbeLength, out RaycastHit hit) || hit.Normal.Y < MinGroundNormalY)
            {
                continue;
            }

            // The tread's plane, evaluated under the ankle.
            Vector3 n = hit.Normal;
            float support = hit.Point.Y - (n.X * (ankle.X - hit.Point.X) + n.Z * (ankle.Z - hit.Point.Z)) / n.Y;

            if (support > height)
            {
                height = support;
                normal = n;
                found = true;
            }
        }

        return found;
    }
}
