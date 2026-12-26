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
/// The character you steer. The script only says how fast it walks and what it wants to do; the
/// animation graph Adventurer.mktanimgraph makes the poses of it. The clips answer with events: a
/// foot that lands, the bolt that leaves the crossbow, the moment it is loaded again.
/// </summary>
[RequireComponent(typeof(CharacterController))]
public sealed class LabHero : Behaviour, IDemoVisitor
{
    [Header("Movement")]
    public float WalkSpeed = 1.2f;
    public float RunSpeed = 3.5f;
    public float JumpSpeed = 4.5f;

    [Tooltip("Seconds the graph's speeds take to follow.")]
    public float Damping = 0.12f;

    [Header("Crossbow")]
    public int Magazine = 4;
    public float Impulse = 32f;

    [Tooltip("Seconds it stays raised after a shot.")]
    public float RaisedSeconds = 2f;

    [Header("Controls")]
    public Key ReloadKey = Key.R;
    public Key DodgeKey = Key.Q;

    [Header("Scene")]
    public string CameraName = "Orbit camera";
    public string CrosshairName = "Crosshair";
    public string BoltName = "Bolt";
    public int BoltCount = 4;

    private const float MaxStep = 0.05f;
    private const float SpeedResponse = 10f;
    private const float TurnResponse = 14f;
    private const float Range = 100f;
    private const float FallLimit = -5f;
    private const float HalfTurn = 180f;
    // Shots start this far in front of the hand, outside the character.
    private const float Muzzle = 0.6f;
    private const string DodgeState = "Dodge";

    private readonly List<LabBolt> _quiver = [];
    private readonly Random _random = new(40);
    private CharacterController _character = null!;
    private Animator _animator = null!;
    private SpringArm _arm = null!;
    private AudioSource? _audio;
    private Canvas? _crosshair;
    private Vector3 _spawn;
    private Vector3 _velocity;
    private bool _holdsUp;
    private float _raised;
    private float _dodgeStarts;
    private int _bolts;
    private int _next;
    private int _hand;

    /// <summary>A trigger of the graph was fired; the twin fires it too.</summary>
    public event Action<string>? Triggered;

    public Animator Animator => _animator;

    public Vector3 Position => Transform.Position;

    public IReadOnlyList<DemoKey> Keys { get; } =
    [
        new("WASD", "Walk"), new("Shift", "Run"), new("Space", "Jump"), new("Q", "Dodge"), new("R", "Reload"), new("Left mouse", "Shoot"), new("Right mouse", "Look around"),
    ];

    public void Visit(Vector3 position, Vector3 target)
    {
        Vector3 direction = target - position;
        Transform.LocalPosition = position;
        _velocity = Vector3.Zero;
        _arm.Yaw = MathF.Atan2(-direction.X, -direction.Z) * Mathf.Rad2Deg;
    }

    private void Awake()
    {
        _character = GetComponent<CharacterController>()!;
        _animator = Actor.GetComponentInChildren<Animator>() ?? throw new InvalidOperationException("The hero has no Animator.");
        _arm = Actor.Find(CameraName)?.GetComponent<SpringArm>() ?? throw new InvalidOperationException($"{CameraName} has no Spring arm.");
        _audio = GetComponent<AudioSource>();
        _crosshair = Actor.Find(CrosshairName)?.GetComponent<Canvas>();
        _hand = _animator.FindJoint("hand.r");
        _spawn = Transform.LocalPosition;
        _bolts = Magazine;
        DemoVisitor.Current = this;
        Demo.AddControls(panel =>
        {
            panel.Switch("Crossbow raised", () => _holdsUp, raised => _holdsUp = raised, Key.E);
            panel.Readout("State", () => _animator.CurrentState);
            panel.Readout("Bolts", () => $"{_bolts} of {Magazine}");
        });
    }

    private void OnDestroy() => DemoVisitor.Leave(this);

    private void Start()
    {
        for (int index = 0; index < BoltCount; ++index)
        {
            if (Actor.Find($"{BoltName} {index}")?.GetComponent<LabBolt>() is { } bolt)
            {
                _quiver.Add(bolt);
            }
        }
    }

    private void Update()
    {
        float dt = Mathf.Clamp(Time.DeltaTime, 0f, MaxStep);
        SteerCamera();

        _raised = Mathf.Max(_raised - dt, 0f);
        _dodgeStarts = Mathf.Max(_dodgeStarts - dt, 0f);
        bool aims = _holdsUp || _raised > 0f;
        bool dodges = _dodgeStarts > 0f || _animator.CurrentState == DodgeState;

        float yaw = _arm.Yaw * Mathf.Deg2Rad;
        Vector3 ahead = new(-MathF.Sin(yaw), 0f, -MathF.Cos(yaw));
        Vector3 aside = new(MathF.Cos(yaw), 0f, -MathF.Sin(yaw));
        Vector3 wish = aside * DemoInput.Move.X + ahead * DemoInput.Move.Y;
        wish = wish.Magnitude > Mathf.Epsilon ? wish.Normalized : Vector3.Zero;
        float speed = Input.GetKey(Key.LeftShift) ? RunSpeed : WalkSpeed;
        _velocity += (wish * speed - _velocity) * (1f - MathF.Exp(-SpeedResponse * dt));

        if (dodges)
        {
            // The clip carries the character: its root motion moves the controller.
            _character.Move(Vector3.Zero);
        }
        else
        {
            Walk(dt, wish, aims);
        }

        _animator.SetBool("Grounded", _character.IsGrounded);
        _animator.SetBool("Aim", aims);
        UseCrossbow();

        if (Transform.LocalPosition.Y < FallLimit)
        {
            Transform.LocalPosition = _spawn;
        }

        _crosshair?.SetText("Crosshair", aims ? "+" : "");
    }

    private void Walk(float dt, Vector3 wish, bool aims)
    {
        // Aiming, it faces where the camera looks and walks sideways; otherwise it turns to where it goes.
        if (aims || wish != Vector3.Zero)
        {
            float heading = aims ? _arm.Yaw + HalfTurn : MathF.Atan2(wish.X, wish.Z) * Mathf.Rad2Deg;
            Vector3 angles = Transform.LocalEulerAngles;
            angles.Y += Mathf.DeltaAngle(angles.Y, heading) * (1f - MathF.Exp(-TurnResponse * dt));
            Transform.LocalEulerAngles = angles;
        }

        float turn = Transform.LocalEulerAngles.Y * Mathf.Deg2Rad;
        Vector3 forward = new(MathF.Sin(turn), 0f, MathF.Cos(turn));
        Vector3 right = new(-MathF.Cos(turn), 0f, MathF.Sin(turn));
        _animator.SetFloat("Forward", Vector3.Dot(_velocity, forward), Damping);
        _animator.SetFloat("Side", Vector3.Dot(_velocity, right), Damping);

        bool jumps = Input.GetKeyDown(Key.Space) && _character.IsGrounded;
        _character.Move(_velocity, jumps ? JumpSpeed : 0f);

        if (jumps)
        {
            Fire("Jump");
        }

        if (Input.GetKeyDown(DodgeKey) && _character.IsGrounded)
        {
            Dodge(wish, aims, forward, right);
        }
    }

    // Picks the dodge that goes where the keys point; standing, it hops back.
    private void Dodge(Vector3 wish, bool aims, Vector3 forward, Vector3 right)
    {
        Vector2 way = new(0f, -1f);

        if (wish != Vector3.Zero && aims)
        {
            way = new Vector2(Vector3.Dot(wish, right), Vector3.Dot(wish, forward));
        }
        else if (wish != Vector3.Zero)
        {
            Transform.LocalEulerAngles = new Vector3(0f, MathF.Atan2(wish.X, wish.Z) * Mathf.Rad2Deg, 0f);
            way = new Vector2(0f, 1f);
        }

        _animator.SetFloat("Side", way.X);
        _animator.SetFloat("Forward", way.Y);
        _velocity = Vector3.Zero;
        // The graph gets there with the next update of the animation.
        _dodgeStarts = 0.1f;
        Fire("Dodge");
    }

    private void UseCrossbow()
    {
        bool shoots = Input.IsPointerOver && Input.GetMouseButtonDown(MouseButton.Left);

        if (Input.GetKeyDown(ReloadKey) || (shoots && _bolts == 0))
        {
            Fire("Reload");
        }
        else if (shoots)
        {
            _raised = RaisedSeconds;
            Fire("Shoot");
        }
    }

    /// <summary>What the clips call out ( Clip Settings of Rogue.glb ).</summary>
    private void OnAnimationEvent(string name)
    {
        switch (name)
        {
            case "Step":
                PlaySound("Step", 0.35f);
                break;
            case "Shot" when _bolts > 0:
                Shoot();
                break;
            case "Loaded":
                _bolts = Magazine;
                PlaySound("Load", 0.8f);
                break;
        }
    }

    private void Shoot()
    {
        --_bolts;
        PlaySound("Shot", 1f);
        Vector3 hand = _animator.GetJointPosition(_hand);
        Vector3 way = (_arm.GetAimPoint(Range) - hand).Normalized;
        Vector3 from = hand + way * Muzzle;
        bool hits = Physics.Raycast(from, way, out RaycastHit hit, Range);

        if (_quiver.Count > 0)
        {
            _quiver[_next].Fly(from, hits ? hit.Point : from + way * Range, hits ? hit.Actor?.GetComponent<LabKnight>() : null, way * Impulse);
            _next = (_next + 1) % _quiver.Count;
        }
    }

    private void Fire(string trigger)
    {
        _animator.SetTrigger(trigger);
        Triggered?.Invoke(trigger);
    }

    private void SteerCamera()
    {
        if (!Input.IsPointerOver)
        {
            return;
        }

        if (Input.GetMouseButton(MouseButton.Right))
        {
            _arm.Orbit(Input.MouseDelta);
        }

        _arm.Zoom(Input.MouseScrollDelta.Y);
    }

    private void PlaySound(string clip, float volume)
    {
        if (_audio is not null)
        {
            _audio.Volume = volume;
            _audio.Pitch = 0.92f + (float)_random.NextDouble() * 0.16f;
            _audio.PlayClip($"Assets/Audio/{clip}.wav");
        }
    }
}
