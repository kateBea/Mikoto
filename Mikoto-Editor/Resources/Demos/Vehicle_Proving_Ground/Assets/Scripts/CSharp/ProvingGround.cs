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

using System.Globalization;
using Mikoto;

/// <summary>The Rimac test park: driving, instruments, motor and tire sound layers and a mouse orbit
/// camera. It starts in one of nine zones; R puts the car back at the current one.</summary>
/// <remarks>Layout and handling inspiration: https://www.youtube.com/watch?v=QNQDtLFVQMY</remarks>
[RequireComponent(typeof(Vehicle))]
public sealed class ProvingGround : Behaviour, IDemoVisitor
{
    private const float KilometresPerHourPerMetrePerSecond = 3.6f;
    private const float StandardGravity = 9.80665f;
    private const float DialMaximumSpeed = 360.0f;
    private const float MaximumSpeedKilometresPerHour = 300.0f;
    private const float SpeedLimiterFadeKilometresPerHour = 2.0f;
    private const float DialStartAngle = 135.0f;
    private const float DialSweep = 270.0f;
    private const float CameraYawSensitivity = 0.16f;
    private const float CameraPitchSensitivity = 0.12f;
    private const float MinimumCameraPitch = -80.0f;
    private const float MaximumCameraPitch = 80.0f;
    private const float NearestCameraDistance = 4.0f;
    private const float FarthestCameraDistance = 16.0f;
    private const float MinimumPower = 0.25f;
    private const float ZoomPerNotch = 0.12f;
    private const float CameraTargetHeight = 0.25f;
    private const float CameraWallMargin = 0.2f;
    private const float CameraNearest = 0.25f;

    // The ground is 3.162 km across; a car below this fell off it.
    private const float FallLimit = -30.0f;

    // Steering keeps the full 38-degree lock up to this speed ( metres per second, 43 km/h ), then
    // tapers by this much per metre per second, never below the minimum share.
    private const float FullSteeringSpeed = 12.0f;
    private const float HighSpeedSteeringReduction = 0.025f;
    private const float MinimumSteeringShare = 0.45f;
    private const float SteeringResponse = 20.0f;

    // Instruments refresh their text this often; sound this often.
    private const float TextInterval = 0.1f;
    private const float AudioInterval = 0.05f;

    private static readonly Vector3[] SpawnPositions =
    [
        new(0.0f, 1.1f, -58.0f),
        new(-100.0f, 1.1f, -35.0f),
        new(75.0f, 1.1f, -30.0f),
        new(-48.0f, 1.1f, -110.0f),
        new(1050.0f, 1.1f, -300.0f),
        new(280.0f, 1.1f, 56.0f),
        new(-222.0f, 1.1f, -45.0f),
        new(219.0f, 1.1f, 340.0f),
        new(-231.0f, 1.1f, 330.0f)
    ];

    private static readonly string[] ZoneNames =
    ["Center", "Slalom", "Hills", "Loop", "Circuit", "Spiral", "Tunnel", "Rhythm", "Flyover"];

    private static readonly float[] SpawnHeadings = [0, 0, 0, 0, 0, 90, 0, 0, 0];

    private Vehicle _vehicle = null!;
    private Transform _car = null!;
    private Transform _camera = null!;
    private AudioSource _motor = null!;
    private AudioSource _tires = null!;
    private Canvas _hud = null!;

    private int _currentZone;
    private float _yaw = 180.0f;
    private float _pitch = -6.0f;
    private float _steering;
    private float _displaySpeed;
    private float _displayTime = TextInterval;
    private float _audioTime;
    private float _tripMetres;
    private float _peakSpeed;
    private float _measuredAcceleration;
    private float _previousForwardSpeed;
    private float _power = 1.0f;
    private float _distance = 8.0f;

    public Vector3 Position => _car.Position;

    public IReadOnlyList<DemoKey> Keys { get; } =
    [
        new("WASD", "Drive"),
        new("Space", "Brake"),
        new("Shift", "Handbrake"),
        new("R", "Back to the start of the zone"),
        new("Right mouse", "Look around"),
        new("Wheel", "Zoom"),
    ];

    /// <summary>Goes to the start of the nearest zone.</summary>
    public void Visit(Vector3 position, Vector3 target) =>
        StartAt(Enumerable.Range(0, SpawnPositions.Length).MinBy(zone => (SpawnPositions[zone] - position).Magnitude));

    private void Awake()
    {
        _vehicle = GetComponent<Vehicle>()!;
        _car = Transform;
        _camera = Find("Driving Camera").Transform!;
        _motor = Find("Motor audio").GetComponent<AudioSource>() ?? throw new InvalidOperationException("Motor audio has no AudioSource.");
        _tires = Find("Tire audio").GetComponent<AudioSource>() ?? throw new InvalidOperationException("Tire audio has no AudioSource.");
        _hud = Find("Driving HUD").GetComponent<Canvas>() ?? throw new InvalidOperationException("Driving HUD has no Canvas.");

        Demo.AddControls(panel =>
        {
            panel.Choice("Zone", ZoneNames, () => _currentZone, StartAt, Key.Alpha1);
            panel.Slider("Drive power", MinimumPower, 1, "", () => _power, power => _power = power);
            panel.Slider("Camera distance", NearestCameraDistance, FarthestCameraDistance, "m", () => _distance, distance => _distance = distance, 0.1f);
            panel.Readout("Trip", () => $"{_tripMetres / 1000.0f:0.00} km");
            panel.Readout("Peak", () => $"{_peakSpeed:0} km/h");
            panel.Readout("Acceleration", () => $"{_measuredAcceleration / StandardGravity:+0.00;-0.00;0.00} g");
        });
        DemoVisitor.Current = this;
    }

    private void Start()
    {
        _hud.SetRotation("Speedometer needle", DialStartAngle);
        UpdateCamera();
    }

    private void Update()
    {
        float dt = MathF.Max(0.0f, Time.DeltaTime);
        UpdateRespawn();

        Vector3 velocity = _vehicle.Velocity;
        float speed = velocity.Magnitude;
        float forwardSpeed = _vehicle.ForwardSpeed;
        float throttle = DemoInput.Move.Y;
        float brake = Input.GetKey(Key.Space) || !Input.HasFocus ? 1.0f : 0.0f;
        float handBrake = Input.GetKey(Key.LeftShift) || Input.GetKey(Key.RightShift) ? 1.0f : 0.0f;

        // Brake before reversing, as Jolt's sample does: S stops the car before it backs up.
        // https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Tests/Vehicle/VehicleConstraintTest.cpp
        if (throttle * forwardSpeed < -0.5f)
        {
            throttle = 0.0f;
            brake = 1.0f;
        }

        if (brake > 0.0f || handBrake > 0.0f)
        {
            throttle = 0.0f;
        }

        throttle *= _power;

        // A 300 km/h target, apart from the fixed 360 km/h dial: drive torque fades over the last
        // 2 km/h instead of clamping velocity, so coasting, jumps and descents stay physical.
        if (throttle * forwardSpeed > 0.0f)
        {
            float speedKilometresPerHour = MathF.Abs(forwardSpeed) * KilometresPerHourPerMetrePerSecond;
            throttle *= Mathf.Clamp01((MaximumSpeedKilometresPerHour - speedKilometresPerHour) / SpeedLimiterFadeKilometresPerHour);
        }

        // Keyboard steps are filtered without making a slalom wait for the wheel.
        float steeringLimit = MathF.Max(MinimumSteeringShare, 1.0f / (1.0f + MathF.Max(0.0f, speed - FullSteeringSpeed) * HighSpeedSteeringReduction));
        float desiredSteering = DemoInput.Move.X * steeringLimit;
        _steering += (desiredSteering - _steering) * (1.0f - MathF.Exp(-dt * SteeringResponse));
        _vehicle.SetInputs(throttle, _steering, brake, handBrake);

        UpdateInstruments(dt, speed, forwardSpeed, throttle, MathF.Max(brake, handBrake));
        UpdateAudio(dt, velocity, speed, forwardSpeed, throttle, brake, handBrake);
    }

    // After physics moved the car.
    private void LateUpdate() => UpdateCamera();

    private void OnDestroy()
    {
        DemoVisitor.Leave(this);
        _vehicle?.SetInputs(0.0f, 0.0f, 0.0f);
        _motor?.Stop();
        _tires?.Stop();
    }

    private static Actor Find(string name) => Actor.Find(name) ?? throw new InvalidOperationException($"Missing proving-ground actor: {name}");

    private void UpdateRespawn()
    {
        if (Input.GetKeyDown(Key.R) || _car.LocalPosition.Y < FallLimit)
        {
            StartAt(_currentZone);
        }
    }

    private void StartAt(int zone)
    {
        _currentZone = zone;
        _vehicle.ResetPose(SpawnPositions[_currentZone], new Vector3(0.0f, SpawnHeadings[_currentZone], 0.0f));
        _steering = 0.0f;
        _previousForwardSpeed = 0.0f;
        _measuredAcceleration = 0.0f;
        _yaw = 180.0f + SpawnHeadings[_currentZone];
    }

    private void UpdateCamera()
    {
        _distance = Mathf.Clamp(_distance * MathF.Exp(-Input.MouseScrollDelta.Y * ZoomPerNotch), NearestCameraDistance, FarthestCameraDistance);
        float distance = _distance;

        // The view stays where it was left after the drag; mouse deltas are per frame already.
        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            Vector2 delta = Input.MouseDelta;
            _yaw -= delta.X * CameraYawSensitivity;
            _pitch = Mathf.Clamp(_pitch - delta.Y * CameraPitchSensitivity, MinimumCameraPitch, MaximumCameraPitch);
        }

        _yaw = Mathf.Repeat(_yaw + 180.0f, 360.0f) - 180.0f;
        float yaw = _yaw * Mathf.Deg2Rad;
        float pitch = _pitch * Mathf.Deg2Rad;
        Vector3 offset = new(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch));
        Vector3 target = _car.LocalPosition + Vector3.Up * CameraTargetHeight;

        // The level's static colliders stop the orbit going behind what it looks at.
        if (Physics.RaycastStatic(target, offset, out RaycastHit hit, distance))
        {
            distance = MathF.Max(CameraNearest, hit.Distance - CameraWallMargin);
        }

        _camera.LocalPosition = target + offset * distance;
        _camera.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    private void UpdateInstruments(float dt, float speed, float forwardSpeed, float throttle, float brake)
    {
        float kmh = speed * KilometresPerHourPerMetrePerSecond;
        _tripMetres += speed * dt;
        _peakSpeed = MathF.Max(_peakSpeed, kmh);

        // Only the needle is smoothed, never the physics; a fixed dial scale keeps its ticks true.
        _displaySpeed += (kmh - _displaySpeed) * (1.0f - MathF.Exp(-dt * 14.0f));
        _hud.SetRotation("Speedometer needle", DialStartAngle + DialSweep * Mathf.Clamp01(_displaySpeed / DialMaximumSpeed));
        _hud.SetValue("Throttle meter", MathF.Abs(throttle));
        _hud.SetValue("Brake meter", brake);

        if (dt > 0.0001f)
        {
            _measuredAcceleration += ((forwardSpeed - _previousForwardSpeed) / dt - _measuredAcceleration) * (1.0f - MathF.Exp(-dt * 5.0f));
        }

        _previousForwardSpeed = forwardSpeed;
        _displayTime += dt;

        if (_displayTime < TextInterval)
        {
            return;
        }

        _displayTime = 0.0f;
        _hud.SetText("Speed readout", kmh.ToString("000", CultureInfo.InvariantCulture));
        _hud.SetText("Direction readout", forwardSpeed < -0.5f ? "R" : forwardSpeed > 0.5f ? "D" : "N");
    }

    private void UpdateAudio(float dt, Vector3 velocity, float speed, float forwardSpeed, float throttle, float brake, float handBrake)
    {
        _audioTime += dt;

        if (_audioTime < AudioInterval)
        {
            return;
        }

        _audioTime = 0.0f;
        float planarSpeed = MathF.Sqrt(velocity.X * velocity.X + velocity.Z * velocity.Z);
        float lateralSpeed = MathF.Sqrt(MathF.Max(0.0f, planarSpeed * planarSpeed - forwardSpeed * forwardSpeed));

        // Sound-design layers driven by speed and load, not a measured motor model. Tire squeal
        // uses lateral motion and braking as a proxy for wheel slip, which the API does not give.
        // Motor: https://opengameart.org/content/generator-loop ( YCbCr, CC0 ).
        // Tires: https://opengameart.org/content/car-tire-squeal-skid-loop ( audible-edge / Tom Haigh,
        // loop by qubodup, CC BY 3.0 ). See the asset notices.
        float motorGain = 0.03f + MathF.Abs(throttle) * 0.18f + Mathf.Clamp01(speed / 100.0f) * 0.08f;
        Play(_motor, motorGain, 0.65f + Mathf.Clamp01(speed / 75.0f) * 1.6f);

        float skid = Mathf.Clamp((lateralSpeed - 2.0f) * 0.08f + (brake * 0.12f + handBrake * 0.5f) * Mathf.Clamp01(planarSpeed / 15.0f), 0.0f, 0.6f);
        Play(_tires, skid, 0.95f + Mathf.Clamp01(planarSpeed / 90.0f) * 0.2f);
    }

    private static void Play(AudioSource source, float volume, float pitch)
    {
        source.Volume = volume;
        source.Pitch = pitch;

        if (!source.IsPlaying)
        {
            source.Play();
        }
    }
}
