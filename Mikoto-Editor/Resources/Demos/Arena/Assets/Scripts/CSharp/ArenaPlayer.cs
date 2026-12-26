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

/// <summary>What a player wants in one step of the simulation. It is sent all the time, so it is small.</summary>
public struct ArenaInput
{
    public Vector2 Direction;
    public float Yaw;
    public bool Runs;
    public bool Jumps;
    public bool Aims;
}

/// <summary>
/// A player's character. Walking is predicted: Simulate runs at once on the player's own machine, and again on the server, which
/// has the last word. Shots and health belong to the server alone.
/// </summary>
[RequireComponent(typeof(CharacterController))]
public sealed class ArenaPlayer : PredictedBehaviour<ArenaInput>
{
    public const int FullHealth = 100;

    private const float SpeedResponse = 12f;
    private const float AirResponse = 2f;
    private const float HalfTurn = 180f;
    private const float Range = 80f;
    private const float HandHeight = 1.25f;
    private const float RaisedSeconds = 1.5f;
    private const float ShotSeconds = 0.4f;
    private const float TracerSeconds = 0.06f;
    private const float ReturnSeconds = 3f;
    private const float DoorReach = 3f;
    private const float FallLimit = -5f;

    // The server measures a little more loosely than the player's machine: their clocks aren't the same.
    private const float ShotTolerance = 0.8f;
    private const float HandTolerance = 3f;

    private static readonly Color[] Colors = [new(1f, 1f, 1f, 1f), new(0.2f, 0.6f, 1f, 1f), new(1f, 0.35f, 0.15f, 1f), new(0.3f, 0.9f, 0.35f, 1f), new(1f, 0.8f, 0.15f, 1f)];

    public float WalkSpeed = 2.4f;
    public float RunSpeed = 4.6f;
    public float JumpSpeed = 4.8f;
    public int Damage = 20;

    [Tooltip("How hard a shot pushes a crate.")]
    public float Push = 90f;

    [Replicated(OnChanged = nameof(OnHealthChanged))]
    [HideInInspector]
    public int Health = FullHealth;

    [Replicated]
    [HideInInspector]
    public int Score;

    [Replicated]
    [HideInInspector]
    public string PlayerName = "";

    /// <summary>It carries over from step to step, so it has to be corrected with the position.</summary>
    [Replicated(Predicted = true)]
    [HideInInspector]
    public Vector3 Velocity;

    private ArenaGame _game = null!;
    private NetworkActor _network = null!;
    private CharacterController _character = null!;
    private Animator _animator = null!;
    private AudioSource _audio = null!;
    private SpringArm _arm = null!;
    private Transform _camera = null!;
    private Transform _picture = null!;
    private Transform _name = null!;
    private Transform _tracer = null!;
    private bool _jumps;
    private float _raised;
    private double _nextShot;
    private double _nextAllowedShot;
    private float _tracerLeft;
    private double _returns;

    public bool IsMine => _network.IsOwner;

    public bool IsDown => Health <= 0;

    public string ShownName => PlayerName.Length > 0 ? PlayerName : "You";

    private void Awake()
    {
        _game = Actor.Find("Game")!.GetComponent<ArenaGame>()!;
        _network = GetComponent<NetworkActor>()!;
        _character = GetComponent<CharacterController>()!;
        _animator = GetComponentInChildren<Animator>()!;
        _audio = GetComponent<AudioSource>()!;
        _camera = Actor.Find("Orbit camera")!.Transform!;
        _arm = _camera.Actor.GetComponent<SpringArm>()!;
        _picture = Transform.Find("Picture")!;
        _name = Transform.Find("Name plate")!;
        _tracer = Transform.Find("Tracer")!;
        _tracer.Actor.SetActive(false);
        _game.Add(this);
    }

    private void OnDestroy() => _game?.Remove(this);

    protected override ArenaInput ReadInput()
    {
        float yaw = _arm.Yaw * Mathf.Deg2Rad;
        Vector3 ahead = new(-MathF.Sin(yaw), 0f, -MathF.Cos(yaw));
        Vector3 aside = new(MathF.Cos(yaw), 0f, -MathF.Sin(yaw));
        Vector3 way = aside * DemoInput.Move.X + ahead * DemoInput.Move.Y;
        bool jumps = _jumps;
        _jumps = false;

        return new ArenaInput
        {
            Direction = new Vector2(way.X, way.Z),
            Yaw = _arm.Yaw + HalfTurn,
            Runs = Input.GetKey(Key.LeftShift),
            Jumps = jumps,
            Aims = _raised > 0f || _arm.Aiming,
        };
    }

    protected override void Simulate(in ArenaInput input, float step)
    {
        Vector3 way = IsDown ? Vector3.Zero : new Vector3(input.Direction.X, 0f, input.Direction.Y);

        if (way.Magnitude > 1f)
        {
            way = way.Normalized;
        }

        bool stands = _character.IsGrounded;
        Vector3 wanted = way * (input.Runs && !input.Aims ? RunSpeed : WalkSpeed);
        Velocity += (wanted - Velocity) * (1f - MathF.Exp(-(stands ? SpeedResponse : AirResponse) * step));

        bool jumps = input.Jumps && stands && !IsDown;
        _character.Move(Velocity, jumps ? JumpSpeed : 0f);
        Transform.LocalEulerAngles = new Vector3(0f, input.Yaw, 0f);

        // After a correction the same steps run again; the picture has shown them already.
        if (!Network.IsReplaying)
        {
            Animate(input, stands, jumps);
        }
    }

    // Everybody else gets the animator's parameters from the server.
    private void Animate(in ArenaInput input, bool stands, bool jumps)
    {
        float turn = input.Yaw * Mathf.Deg2Rad;
        _animator.SetFloat("Forward", Vector3.Dot(Velocity, new Vector3(MathF.Sin(turn), 0f, MathF.Cos(turn))));
        _animator.SetFloat("Side", Vector3.Dot(Velocity, new Vector3(-MathF.Cos(turn), 0f, MathF.Sin(turn))));
        _animator.SetBool("Grounded", stands);
        _animator.SetBool("Aim", input.Aims);

        if (jumps)
        {
            _animator.SetTrigger("Jump");
        }
    }

    private void Update()
    {
        _raised = Mathf.Max(_raised - Time.DeltaTime, 0f);
        _tracerLeft -= Time.DeltaTime;

        if (_tracerLeft <= 0f && _tracer.Actor.ActiveSelf)
        {
            _tracer.Actor.SetActive(false);
        }

        if (IsMine)
        {
            Steer();
        }

        ShowName();

        if (Network.IsServer)
        {
            Return();
        }
    }

    private void Steer()
    {
        if (_arm.Target?.Reference.Actor != Actor.Reference.Actor)
        {
            _arm.Target = Actor;
        }

        _arm.Aiming = Input.GetMouseButton(MouseButton.Right);

        if (Input.IsPointerOver)
        {
            if (_arm.Aiming)
            {
                _arm.Orbit(Input.MouseDelta);
            }

            _arm.Zoom(Input.MouseScrollDelta.Y);
        }

        _jumps |= Input.GetKeyDown(Key.Space);

        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Left) && !IsDown && Time.Elapsed >= _nextShot)
        {
            PullTrigger();
        }

        if (Input.GetKeyDown(Key.E))
        {
            ArenaDoor? door = _game.Doors.MinBy(door => (door.Transform.Position - Transform.Position).Magnitude);

            if (door is not null && (door.Transform.Position - Transform.Position).Magnitude < DoorReach)
            {
                door.CallServer(nameof(ArenaDoor.Use));
            }
        }
    }

    // The player sees and hears the shot now; what it hits, the server says.
    private void PullTrigger()
    {
        _nextShot = Time.Elapsed + ShotSeconds;
        _raised = RaisedSeconds;
        Vector3 from = Transform.Position + Vector3.Up * HandHeight;
        Vector3 way = (_arm.GetAimPoint(Range) - from).Normalized;
        bool hits = Network.Raycast(from, way, out RaycastHit hit, Range, Actor);

        _animator.SetTrigger("Shoot");
        ShowTracer(from, hits ? hit.Point : from + way * Range);
        CallServer(nameof(Shoot), from, way);
    }

    /// <summary>On the server. A message from a player can say anything, so nothing in it is taken for granted.</summary>
    [ServerCall]
    private void Shoot(Vector3 from, Vector3 way)
    {
        Vector3 hand = Transform.Position + Vector3.Up * HandHeight;

        if (IsDown || Time.Elapsed < _nextAllowedShot || (from - hand).Magnitude > HandTolerance || way.Magnitude < Mathf.Epsilon)
        {
            return;
        }

        _nextAllowedShot = Time.Elapsed + ShotSeconds * ShotTolerance;
        way = way.Normalized;

        // Everybody else is where the shooter saw them.
        bool hits = Network.Raycast(from, way, out RaycastHit hit, Range, Actor);

        if (!IsMine)
        {
            _animator.SetTrigger("Shoot");
        }

        CallClients(nameof(ShowShot), from, hits ? hit.Point : from + way * Range);

        if (!hits || hit.Actor is not { } struck)
        {
            return;
        }

        if (struck.GetComponent<ArenaPlayer>() is { IsDown: false } other)
        {
            other.Take(Damage, this);
            CallPlayer(Math.Max(_network.Owner, 1), nameof(ConfirmHit));
        }
        else if (struck.GetComponentInParent<ArenaTarget>() is { IsDown: false } target)
        {
            target.Fall();
            ++Score;
            CallPlayer(Math.Max(_network.Owner, 1), nameof(ConfirmHit));
        }
        else
        {
            struck.GetComponent<Rigidbody>()?.AddForce(way * Push, ForceMode.Impulse);
        }
    }

    [ClientCall(Unreliable = true)]
    private void ShowShot(Vector3 from, Vector3 to)
    {
        if (!IsMine)
        {
            ShowTracer(from, to);
        }
    }

    [ClientCall]
    private void ConfirmHit() => _game.ShowHit();

    private void Take(int damage, ArenaPlayer from)
    {
        Health = Math.Max(Health - damage, 0);

        if (IsDown)
        {
            ++from.Score;
            _returns = Time.Elapsed + ReturnSeconds;
        }
    }

    private void Return()
    {
        bool isLost = Transform.Position.Y < FallLimit;

        if (isLost || (IsDown && Time.Elapsed >= _returns))
        {
            Transform.Position = _game.GetStart(_network.Owner);
            Velocity = Vector3.Zero;
            Health = FullHealth;
        }
    }

    private void OnHealthChanged(int before)
    {
        _picture.Actor.SetActive(!IsDown);

        if (Health < before)
        {
            _audio.PlayClip("Assets/Audio/Hurt.wav");
        }
    }

    // The clips of the graph call it when a foot lands.
    private void OnAnimationEvent(string name)
    {
        if (name == "Step" && Velocity.Magnitude > 1f)
        {
            _audio.PlayClip("Assets/Audio/Step.wav");
        }
    }

    private void ShowTracer(Vector3 from, Vector3 to)
    {
        Vector3 way = to - from;
        _tracer.Actor.SetActive(true);
        _tracer.Position = from + way * 0.5f;
        _tracer.Rotation = Quaternion.LookRotation(way.Normalized);
        Vector3 scale = _tracer.LocalScale;
        scale.Z = way.Magnitude * 0.5f;
        _tracer.LocalScale = scale;
        _tracerLeft = TracerSeconds;
        _audio.PlayClip("Assets/Audio/Shot.wav");
    }

    private void ShowName()
    {
        bool shows = !IsMine && !IsDown;

        if (_name.Actor.ActiveSelf != shows)
        {
            _name.Actor.SetActive(shows);
        }

        if (GetComponent<Outline>() is { } outline)
        {
            outline.Color = Colors[_network.Owner % Colors.Length];
            outline.Enabled = !IsDown;
        }

        if (shows)
        {
            _name.Rotation = _camera.Rotation;
            _name.GetComponent<Text>()!.Value = $"{ShownName}  {Health}";
        }
    }
}
