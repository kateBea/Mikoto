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

/// <summary>Camera-relative locomotion, clip crossfades, and ground-aware foot targets.</summary>
public sealed class PrefabCharacter : EntityScript
{
    /// <summary>Preferred starting player; Tab can select every registered character.</summary>
    public bool StartControlled { get; set; }

    /// <summary>Stable cycle order, independent of the world's script update order.</summary>
    public int SelectionOrder { get; set; }

    private static readonly Dictionary<ulong, PrefabCharacterSelection> _selections = [];
    private PrefabCharacterSelection? _selection;
    private ulong _cameraId;
    private bool _wasControlled;

    private const float DegreesToRadians = MathF.PI / 180.0f;
    private CharacterControllerComponent _character = null!;
    private AnimatorComponent _animator = null!;
    private PrefabOrbitCamera _orbit = null!;
    private PrefabCharacterFeet _feet = null!;
    private Vector3 _spawn;
    private bool _previousToggle;
    private bool _previousJump;
    private bool _jumping;
    private bool _leftGround;
    private float _jumpElapsed;
    private bool _footIkEnabled = true;
    private float _speed;
    private string _clip = string.Empty;

    public override void OnCreate()
    {
        _character = Entity.GetComponent<CharacterControllerComponent>();
        Entity visual = Entity.FindChild("Player visual") ?? throw new InvalidOperationException("Player visual is missing.");
        _animator = visual.GetComponent<AnimatorComponent>();
        Entity camera = Entity.Find("Orbit camera") ?? throw new InvalidOperationException("Orbit camera is missing.");
        TransformComponent cameraTransform = camera.GetComponent<TransformComponent>();
        _cameraId = camera.Id;
        _feet = new PrefabCharacterFeet(Entity, visual, _animator);
        _spawn = Position;
        SetClip("Idle");

        // One selection per shared camera keeps separate worlds independent.
        // OnDestroy releases these references when Play ends or a copy is removed.
        if (!_selections.TryGetValue(_cameraId, out _selection))
        {
            _selection = new PrefabCharacterSelection(cameraTransform);
            _selections.Add(_cameraId, _selection);
        }
        _selection.Register(this);
        _orbit = _selection.GetCamera();
    }

    public override void OnDestroy()
    {
        if (_selection is null)
        {
            return;
        }

        _selection.Unregister(this);
        if (_selection.IsEmpty)
        {
            _selections.Remove(_cameraId);
        }
        _selection = null;
    }

    public override void OnUpdate(float timeStep)
    {
        float dt = Math.Clamp(timeStep, 0.0f, 0.05f);
        bool focused = Input.IsFocused;

        // All copies poll the same edge latch, so holding Tab or updating the
        // newly selected copy later in this frame cannot switch a second time.
        _selection!.UpdateInput(focused && Input.IsKeyPressed(KeyCode.Tab));
        bool controlled = ReferenceEquals(_selection.GetControlledCharacter(), this);
        if (!controlled)
        {
            _wasControlled = false;
            _speed = 0;
            _jumping = false;
            _leftGround = false;
            _character.Move(new Vector3(0), 0);
            bool inactiveGrounded = _character.IsGrounded;
            SetClip(inactiveGrounded ? "Idle" : "Jump");
            _feet.Update(dt, _footIkEnabled && inactiveGrounded);
            return;
        }

        _orbit.SetTarget(EntityId, Position + new Vector3(0, 1.15f, 0));
        if (!_wasControlled)
        {
            _previousJump = Input.IsKeyPressed(KeyCode.Space);
            _previousToggle = Input.IsKeyPressed(KeyCode.I);
            _wasControlled = true;
        }

        _orbit.UpdateInput(focused);

        float x = focused ? Axis(KeyCode.A, KeyCode.D) : 0;
        float z = focused ? Axis(KeyCode.S, KeyCode.W) : 0;
        float yaw = _orbit.GetYaw() * DegreesToRadians;
        Vector3 forward = new(-MathF.Sin(yaw), 0, -MathF.Cos(yaw));
        Vector3 right = new(MathF.Cos(yaw), 0, -MathF.Sin(yaw));
        Vector3 direction = right * x + forward * z;
        bool moving = direction.Length() > 0.01f;
        float targetSpeed = moving ? (Input.IsKeyPressed(KeyCode.LeftShift) ? 4.3f : 1.65f) : 0;
        _speed += (targetSpeed - _speed) * (1.0f - MathF.Exp(-12.0f * dt));

        if (moving)
        {
            direction = direction.Normalized();
            float targetYaw = MathF.Atan2(direction.X, direction.Z) / DegreesToRadians;
            Vector3 rotation = Rotation;
            rotation.Y += MathF.IEEERemainder(targetYaw - rotation.Y, 360.0f) * (1.0f - MathF.Exp(-14.0f * dt));
            Rotation = rotation;
        }

        bool grounded = _character.IsGrounded;
        bool jump = focused && Input.IsKeyPressed(KeyCode.Space);
        bool beginJump = jump && !_previousJump && grounded && !_jumping;
        _previousJump = jump;

        if (beginJump)
        {
            _jumping = true;
            _leftGround = false;
            _jumpElapsed = 0;
        }

        _character.Move(moving ? direction * _speed : new Vector3(0), beginJump ? 4.3f : 0);

        if (_jumping)
        {
            _jumpElapsed += dt;
            _leftGround |= !grounded;

            // Grounded still describes the previous physics step on takeoff.
            // Wait for flight before accepting a landing, then keep the authored
            // one-second jump from looping on a long fall.
            bool landed = _leftGround && grounded;
            bool takeoffBlocked = !_leftGround && _jumpElapsed > 0.25f;
            if (landed || takeoffBlocked)
                _jumping = false;
        }

        string locomotionClip = !moving ? "Idle" : Input.IsKeyPressed(KeyCode.LeftShift) ? "Running" : "Walking";
        SetClip(_jumping && _jumpElapsed < 0.98f ? "Jump" : locomotionClip);

        bool toggle = focused && Input.IsKeyPressed(KeyCode.I);
        if (toggle && !_previousToggle)
            _footIkEnabled = !_footIkEnabled;
        _previousToggle = toggle;

        if ((focused && Input.IsKeyPressed(KeyCode.R)) || Position.Y < -5.0f)
        {
            Position = _spawn;
            _jumping = false;
            _leftGround = false;
            _speed = 0;
        }

        _feet.Update(dt, _footIkEnabled && grounded && !_jumping);
        _orbit.Update(Entity, Position + new Vector3(0, 1.15f, 0), dt);
    }

    private void SetClip(string clip)
    {
        if (_clip == clip)
            return;
        _animator.CrossFade(clip, 0.22f);
        _clip = clip;
    }

    private static float Axis(KeyCode negative, KeyCode positive) =>
        (Input.IsKeyPressed(positive) ? 1 : 0) - (Input.IsKeyPressed(negative) ? 1 : 0);
}

/// <summary>One persistent orbit and focus blend for all characters sharing a camera.</summary>
internal sealed class PrefabOrbitCamera
{
    private const float DegreesToRadians = MathF.PI / 180.0f;
    private const float SwitchDurationSeconds = 0.75f;
    private const float FollowResponse = 16.0f;
    private readonly TransformComponent _camera;
    private ulong? _targetId;
    private Vector3 _focus;
    private Vector3 _switchStartFocus;
    private Vector2 _previousMouse;
    private bool _trackingMouse;
    private bool _switching;
    private float _switchElapsed;
    private float _yaw;
    private float _pitch = -20.0f;
    private float _distance = 5.5f;

    internal PrefabOrbitCamera(TransformComponent camera)
    {
        _camera = camera;
    }

    internal void SetTarget(ulong actorId, Vector3 focus)
    {
        if (_targetId == actorId)
        {
            return;
        }

        // Start from the currently displayed focus, including an interrupted
        // switch. Orbit angles and zoom belong to the camera and stay unchanged.
        _switching = _targetId.HasValue;
        _switchStartFocus = _focus;
        _switchElapsed = 0;
        _targetId = actorId;
        _trackingMouse = false;
        if (!_switching)
        {
            _focus = focus;
        }
    }

    internal float GetYaw() => _yaw;

    internal void UpdateInput(bool focused)
    {
        bool active = focused && Input.IsPointerOver;
        bool rotating = active && Input.IsMouseButtonPressed(MouseButton.Right);
        Vector2 mouse = Input.MousePosition;
        if (rotating && _trackingMouse)
        {
            Vector2 delta = mouse - _previousMouse;
            _yaw = MathF.IEEERemainder(_yaw - delta.X * 0.16f, 360.0f);
            _pitch = Math.Clamp(_pitch - delta.Y * 0.12f, -80.0f, 80.0f);
        }
        _trackingMouse = rotating;
        _previousMouse = mouse;
        if (active)
        {
            _distance = Math.Clamp(_distance - Input.MouseScrollDelta.Y * 0.5f, 2.0f, 10.0f);
        }
    }

    internal void Update(Entity character, Vector3 targetFocus, float dt)
    {
        if (_switching)
        {
            // Time-based smoothstep eases into and out of the handoff. Sampling
            // the new focus every update also follows a character already moving.
            _switchElapsed = MathF.Min(_switchElapsed + dt, SwitchDurationSeconds);
            float progress = _switchElapsed / SwitchDurationSeconds;
            float blend = progress * progress * (3.0f - 2.0f * progress);
            _focus = _switchStartFocus + (targetFocus - _switchStartFocus) * blend;
            _switching = _switchElapsed < SwitchDurationSeconds;
        }
        else
        {
            _focus += (targetFocus - _focus) * (1.0f - MathF.Exp(-FollowResponse * dt));
        }

        float yaw = _yaw * DegreesToRadians;
        float pitch = _pitch * DegreesToRadians;
        Vector3 offset = new Vector3(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch)) * _distance;

        // Keep the existing obstruction check after focus blending, so walls
        // still shorten the orbit without changing its orientation or look target.
        if (character.RaycastStatic(_focus, offset, out Vector3 hit, out _))
        {
            float safeDistance = MathF.Max(0.25f, (hit - _focus).Length() - 0.15f);
            offset = offset.Normalized() * safeDistance;
        }

        _camera.Position = _focus + offset;
        _camera.Rotation = new Vector3(_pitch, _yaw, 0);
    }
}

/// <summary>Shared camera ownership and edge-triggered cycling for the demo's prefab instances.</summary>
internal sealed class PrefabCharacterSelection
{
    private readonly List<PrefabCharacter> _characters = [];
    private readonly PrefabOrbitCamera _camera;
    private PrefabCharacter? _controlled;
    private bool _previousSwitch;

    internal PrefabCharacterSelection(TransformComponent camera)
    {
        _camera = new PrefabOrbitCamera(camera);
    }

    internal bool IsEmpty => _characters.Count == 0;

    internal void Register(PrefabCharacter character)
    {
        _characters.Add(character);
        _characters.Sort((left, right) =>
        {
            int order = left.SelectionOrder.CompareTo(right.SelectionOrder);
            return order != 0 ? order : left.EntityId.CompareTo(right.EntityId);
        });

        if (_controlled is null || character.StartControlled)
        {
            _controlled = character;
        }
    }

    internal void Unregister(PrefabCharacter character)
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

    internal void UpdateInput(bool switchPressed)
    {
        if (switchPressed && !_previousSwitch && _characters.Count > 0)
        {
            int index = _controlled is null ? -1 : _characters.IndexOf(_controlled);
            _controlled = _characters[(index + 1) % _characters.Count];
        }
        _previousSwitch = switchPressed;
    }

    internal PrefabOrbitCamera GetCamera() => _camera;

    internal PrefabCharacter? GetControlledCharacter() => _controlled;
}

/// <summary>Supplies targets to the native two-bone solver; it does not implement a second IK solver.</summary>
internal sealed class PrefabCharacterFeet
{
    private const float PlantedToeOutDegrees = 6.0f;
    private const float KneeOutDegrees = 12.0f;
    private readonly Entity _entity;
    private readonly AnimatorComponent _animator;
    private readonly TransformComponent _actor;
    private readonly TransformComponent _visual;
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
    private readonly float[] _idleHeights = [0.05574059f, 0.05318388f];
    private float _pelvisOffset;
    private float _clearanceOffset;

    internal PrefabCharacterFeet(Entity entity, Entity visual, AnimatorComponent animator)
    {
        _entity = entity;
        _animator = animator;
        _actor = entity.GetComponent<TransformComponent>();
        _visual = visual.GetComponent<TransformComponent>();
        Vector3 origin = _visual.Position;
        _visualOrigin = new Vector3(origin.X, 0, origin.Z);
        _visual.Position = _visualOrigin;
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
                throw new InvalidOperationException("Xbot foot chain was not found in the imported skeleton.");

            // Clear constraints left by a previous script instance, including the
            // old toe-flattening slots. A reload must start from the sampled pose.
            Vector3 up = new(0, 1, 0);
            animator.SetTwoBoneIK(i, _hips[i], _knees[i], _ankles[i], new Vector3(0), up, 0);
            animator.SetAimIK(i, _ankles[i], new Vector3(0), up, new Vector3(0, 0, 1), up, 0);
            animator.SetAimIK(i + 2, _toes[i], new Vector3(0), up, new Vector3(0, 0, 1), up, 0);
        }
    }

    internal void Update(float dt, bool enabled)
    {
        Vector3 up = new(0, 1, 0);
        float yaw = _actor.Rotation.Y * MathF.PI / 180.0f;
        Vector3 heading = new(MathF.Sin(yaw), 0, MathF.Cos(yaw));
        Vector3 actorPosition = _actor.Position;
        float support = actorPosition.Y;

        // Compare foot support to the actor's support, not a fixed ankle height.
        // Character collision padding must not activate IK on an otherwise flat floor.
        if (enabled && _entity.RaycastStatic(actorPosition + up * 0.15f, up * -0.4f, out Vector3 actorHit, out Vector3 actorNormal) &&
            actorNormal.Y > 0.6f && MathF.Abs(actorHit.Y - actorPosition.Y) < 0.08f)
            support = actorHit.Y;

        float desiredClearance = enabled ? Math.Clamp(support - actorPosition.Y, -0.08f, 0.08f) : 0;
        float amount = 0;
        float desiredPelvis = 0;

        for (int i = 0; i < 2; ++i)
        {
            Vector3 foot = _animator.GetAnimatedJointPosition(_ankles[i]);
            Vector3 toe = _animator.GetAnimatedJointPosition(_toes[i]);
            Vector3 toeDirection = toe - foot;
            Vector3 forward = new(toeDirection.X, 0, toeDirection.Z);
            forward = forward.Length() > 0.001f ? forward.Normalized() : heading;
            foot -= up * (_pelvisOffset + _clearanceOffset);
            _feet[i] = foot;
            _normals[i] = up;
            _contacts[i] = 0;
            _terrainOffsets[i] = 0;

            if (enabled && ProbeSupport(foot, forward, out float floor, out Vector3 normal))
            {
                float offset = floor - support;
                if (offset >= -0.45f && offset <= 0.35f)
                {
                    float lift = foot.Y - actorPosition.Y - _idleHeights[i];
                    float swing = Math.Clamp((lift - 0.025f) / 0.125f, 0, 1);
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

        desiredPelvis = Math.Clamp(desiredPelvis, -0.22f, 0);
        _pelvisOffset += (desiredPelvis - _pelvisOffset) * (1.0f - MathF.Exp(-14.0f * dt));
        if (MathF.Abs(_pelvisOffset) < 0.0001f)
            _pelvisOffset = 0;
        // Account for capsule padding with one visual translation, without solving
        // or flattening any joints on level ground.
        _clearanceOffset += (desiredClearance - _clearanceOffset) * (1.0f - MathF.Exp(-20.0f * dt));
        _visual.Position = _visualOrigin + up * (_pelvisOffset + _clearanceOffset);

        // Flat terrain contributes exactly zero. Idle/walk/run retain the original
        // animation instead of being re-solved against an assumed flat-foot pose.
        float influence = enabled ? Math.Clamp((MathF.Max(amount, MathF.Abs(_pelvisOffset)) - 0.004f) / 0.025f, 0, 1) : 0;
        float blend = 1.0f - MathF.Exp(-18.0f * dt);
        Vector3 soleForward = new(0, 0, 1);
        Vector3 actorLeft = Vector3.Cross(up, heading);
        float kneeAngle = KneeOutDegrees * (MathF.PI / 180.0f);

        for (int i = 0; i < 2; ++i)
        {
            _weights[i] += (_contacts[i] * influence - _weights[i]) * blend;
            if (_weights[i] < 0.0001f)
                _weights[i] = 0;
            float weight = _weights[i];
            Vector3 normal = _normals[i];
            Vector3 target = _feet[i] + up * (_terrainOffsets[i] + _clearanceOffset);
            Vector3 posedFoot = _feet[i] + up * (_pelvisOffset + _clearanceOffset);
            Vector3 solvedFoot = posedFoot + (target - posedFoot) * weight;
            // Mirror the bend direction about the character's heading. Both
            // Xbot knees still hinge about local -X as the ankle reaches the tread.
            float side = i == 0 ? 1.0f : -1.0f;
            Vector3 kneePole = heading * MathF.Cos(kneeAngle) + actorLeft * (side * MathF.Sin(kneeAngle));
            _animator.SetTwoBoneIK(i, _hips[i], _knees[i], _ankles[i], target, kneePole, weight,
                middleAxis: new Vector3(-1, 0, 0));

            // Turn around the tread normal so the sole stays flush even on a slope.
            // Xbot faces +Z and its left leg is on the model's +X side.
            Vector3 tangent = (heading - normal * Vector3.Dot(heading, normal)).Normalized();
            Vector3 left = Vector3.Cross(normal, tangent);
            float angle = side * PlantedToeOutDegrees * (MathF.PI / 180.0f);
            Vector3 footHeading = tangent * MathF.Cos(angle) + left * MathF.Sin(angle);
            // Aim IK takes a point. A distant target keeps small differences
            // between the requested and reachable ankle height from pitching the foot.
            _animator.SetAimIK(i, _ankles[i], solvedFoot + footHeading * 10.0f, normal, soleForward, up, weight);
        }
    }

    private bool ProbeSupport(Vector3 ankle, Vector3 forward, out float height, out Vector3 normal)
    {
        bool found = false;
        height = float.NegativeInfinity;
        normal = new Vector3(0, 1, 0);

        // Use the ankle and heel as support. A toe reaching past a riser must
        // not lift the entire foot to the next tread before it steps onto it.
        for (int probe = 0; probe < 2; ++probe)
        {
            Vector3 origin = ankle - forward * (probe == 0 ? 0 : 0.055f) + new Vector3(0, 0.45f, 0);
            if (!_entity.RaycastStatic(origin, new Vector3(0, -1.1f, 0), out Vector3 hit, out Vector3 surfaceNormal) || surfaceNormal.Y < 0.6f)
                continue;
            float support = hit.Y - (surfaceNormal.X * (ankle.X - hit.X) + surfaceNormal.Z * (ankle.Z - hit.Z)) / surfaceNormal.Y;
            if (support > height)
            {
                height = support;
                normal = surfaceNormal;
                found = true;
            }
        }

        return found;
    }
}

/// <summary>Independent aim/reach exhibits keep running while the player explores.</summary>
