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

/// <summary>A pedestrian of Video_Neighborhood: walks its route through the character controller,
/// keeps clear of other pedestrians, steps around obstacles, stops to watch the screens and turns
/// back when the way stays blocked.</summary>
[RequireComponent(typeof(CharacterController))]
public sealed class VideoTownPedestrian : Behaviour
{
    private const float MaxStep = 0.05f;
    private const float ArriveDistance = 0.24f;
    private const float MinWalkSpeed = 0.5f;
    private const float MaxWalkSpeed = 2.0f;
    private const float WalkingThreshold = 0.2f;

    // Pedestrians nearer than this push apart, and the one behind slows to this share.
    private const float PersonalSpace = 1.0f;
    private const float SeparationStrength = 0.7f;
    private const float FollowDistance = 0.65f;
    private const float FollowSpeedShare = 0.15f;

    // Obstacle probes: this far ahead, from this height, against walls steeper than this.
    private const float ProbeDistance = 0.7f;
    private const float ProbeHeight = 0.85f;
    private const float MinFloorNormalY = 0.6f;

    // Stuck this long, a pedestrian turns back; stuck means moving less than this a frame.
    private const float BacktrackSeconds = 3.0f;
    private const float StuckDistance = 0.001f;
    private const float StuckIdleSeconds = 0.7f;
    private const float TurnResponse = 9.0f;
    private const float CrossFadeSeconds = 0.24f;
    private const float FallLimit = -5.0f;

    // The big screen the pedestrians stop to watch, and how near they must be.
    private static readonly Vector3 DisplayPosition = new(36.0f, 0.0f, -9.0f);
    private const float DisplayWatchDistance = 10.0f;

    public int Route;
    public int StartWaypoint;
    public float WalkSpeed = 1.35f;

    [Tooltip("The scene actor with this pedestrian's Animator.")]
    public string VisualName = string.Empty;

    private static readonly List<VideoTownPedestrian> ActivePedestrians = [];

    private CharacterController _character = null!;
    private Animator _animator = null!;
    private FootPlacement _feet = null!;
    private TownRoutePoint[] _route = [];
    private Vector3 _spawn;
    private Vector3 _position;
    private Vector3 _previousPosition;
    private int _waypoint;
    private int _routeDirection = 1;
    private float _waitRemaining;
    private float _blockedTime;
    private string _clip = string.Empty;

    private ulong Id => Actor.Reference.Actor;

    private void Awake()
    {
        _character = GetComponent<CharacterController>()!;
        Actor visual = Actor.Find(VisualName) ?? throw new InvalidOperationException("Pedestrian visual is missing: " + VisualName);
        _animator = visual.GetComponent<Animator>() ?? throw new InvalidOperationException(VisualName + " has no Animator.");
        _feet = new FootPlacement(Transform, visual.Transform!, _animator);
        _route = VideoTownRoutes.Get(Route);
        _waypoint = Wrap(StartWaypoint + 1);
        _spawn = Transform.LocalPosition;
        _position = _spawn;
        _previousPosition = _spawn;

        // A stagger from the actor id, so the crowd does not set off in step.
        _waitRemaining = (Id % 7) * 0.17f;
        ActivePedestrians.Add(this);
        SetClip("Idle");
    }

    private void OnDestroy() => ActivePedestrians.Remove(this);

    private void Update()
    {
        float dt = Mathf.Clamp(Time.DeltaTime, 0.0f, MaxStep);

        if (dt <= 0.0f)
        {
            return;
        }

        _position = Transform.LocalPosition;

        if (_position.Y < FallLimit)
        {
            Transform.LocalPosition = _spawn;
            _position = _spawn;
            _waitRemaining = 0.8f;
            _blockedTime = 0;
        }

        if (_waitRemaining > 0.0f)
        {
            _waitRemaining -= dt;
            LookAtNearbyDisplay(dt);
            Rest(dt);
            _previousPosition = _position;
            return;
        }

        TownRoutePoint target = _route[_waypoint];
        float x = target.X - _position.X;
        float z = target.Z - _position.Z;
        float distance = MathF.Sqrt(x * x + z * z);

        if (distance < ArriveDistance)
        {
            _waitRemaining = target.Wait;
            _waypoint = Wrap(_waypoint + _routeDirection);
            Rest(dt);
            _previousPosition = _position;
            return;
        }

        x /= distance;
        z /= distance;
        float speed = Mathf.Clamp(WalkSpeed, MinWalkSpeed, MaxWalkSpeed);
        float separationX = 0;
        float separationZ = 0;

        // Peers keep their last position, so steering never searches the scene.
        foreach (VideoTownPedestrian peer in ActivePedestrians)
        {
            if (peer == this)
            {
                continue;
            }

            float dx = _position.X - peer._position.X;
            float dz = _position.Z - peer._position.Z;
            float squaredDistance = dx * dx + dz * dz;

            if (squaredDistance < 0.0001f || squaredDistance > PersonalSpace * PersonalSpace)
            {
                continue;
            }

            float weight = (PersonalSpace - MathF.Sqrt(squaredDistance)) * SeparationStrength / squaredDistance;
            separationX += dx * weight;
            separationZ += dz * weight;

            // The one ahead goes first instead of two capsules pushing forever.
            float ahead = -(dx * x + dz * z);

            if (ahead > 0 && squaredDistance < FollowDistance * FollowDistance && Id > peer.Id)
            {
                speed *= FollowSpeedShare;
            }
        }

        x += separationX;
        z += separationZ;
        float steeringLength = MathF.Sqrt(x * x + z * z);

        if (steeringLength > 0.001f)
        {
            x /= steeringLength;
            z /= steeringLength;
        }

        // The route navigates; these short probes step around a fixture in the way.
        Vector3 probe = _position + Vector3.Up * ProbeHeight;

        if (Blocked(probe, x, z))
        {
            float rightX = z;
            float rightZ = -x;

            if (!Blocked(probe, rightX, rightZ))
            {
                x = rightX;
                z = rightZ;
            }
            else if (!Blocked(probe, -rightX, -rightZ))
            {
                x = -rightX;
                z = -rightZ;
            }
            else
            {
                speed = 0;
            }
        }

        float movedX = _position.X - _previousPosition.X;
        float movedZ = _position.Z - _previousPosition.Z;
        _blockedTime = movedX * movedX + movedZ * movedZ < StuckDistance * StuckDistance ? _blockedTime + dt : 0;

        if (_blockedTime > BacktrackSeconds)
        {
            // Back along the same safe pavement when an obstruction does not clear.
            _routeDirection = -_routeDirection;
            _waypoint = Wrap(_waypoint + _routeDirection);
            _waitRemaining = 0.6f;
            _blockedTime = 0;
            Rest(dt);
        }
        else
        {
            _character.Move(new Vector3(x * speed, 0, z * speed));

            if (speed > WalkingThreshold)
            {
                TurnTowards(x, z, dt);
            }

            SetClip(speed > WalkingThreshold && _blockedTime < StuckIdleSeconds ? "Walking" : "Idle");
            _feet.Update(dt, _character.IsGrounded);
        }

        _previousPosition = _position;
    }

    private static bool Blocked(Vector3 origin, float x, float z)
    {
        return Physics.RaycastStatic(origin, new Vector3(x, 0, z), out RaycastHit hit, ProbeDistance) && hit.Normal.Y < MinFloorNormalY;
    }

    // Near the big screen, or on the cinema forecourt, a waiting pedestrian turns to watch.
    private void LookAtNearbyDisplay(float dt)
    {
        float x = DisplayPosition.X - _position.X;
        float z = DisplayPosition.Z - _position.Z;

        if (x * x + z * z < DisplayWatchDistance * DisplayWatchDistance)
        {
            TurnTowards(x, z, dt);
        }
        else if (_position.Z > 15 && MathF.Abs(_position.X) < 8)
        {
            TurnTowards(-_position.X, 25.0f - _position.Z, dt);
        }
    }

    private void TurnTowards(float x, float z, float dt)
    {
        if (x * x + z * z < 0.0001f)
        {
            return;
        }

        float yaw = MathF.Atan2(x, z) * Mathf.Rad2Deg;
        Vector3 angles = Transform.LocalEulerAngles;
        angles.Y += Mathf.DeltaAngle(angles.Y, yaw) * (1.0f - MathF.Exp(-TurnResponse * dt));
        Transform.LocalEulerAngles = angles;
    }

    private void Rest(float dt)
    {
        _character.Move(Vector3.Zero);
        SetClip("Idle");
        _feet.Update(dt, _character.IsGrounded);
    }

    private void SetClip(string name)
    {
        if (_clip == name)
        {
            return;
        }

        _animator.CrossFade(name, CrossFadeSeconds);
        _clip = name;
    }

    private int Wrap(int waypoint) => (waypoint % _route.Length + _route.Length) % _route.Length;
}
