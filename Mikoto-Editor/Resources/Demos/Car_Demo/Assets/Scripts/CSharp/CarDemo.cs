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

/// <summary>Drives the car and moves its follow camera.</summary>
/// <remarks>
/// WASD drives, Space brakes, Shift pulls the handbrake and a right-mouse drag orbits the camera. Car and Driving Camera are
/// root actors.
/// </remarks>
public sealed class CarDemo : Behaviour, IDemoVisitor
{
    private const float CameraYawDegreesPerPixel = 0.16f;
    private const float CameraPitchDegreesPerPixel = 0.12f;
    private const float MinimumCameraPitch = -75.0f;
    private const float MaximumCameraPitch = -5.0f;

    // The camera distance slider spans this range, and the camera looks this high above the car.
    private const float NearestCameraDistance = 4.0f;
    private const float FarthestCameraDistance = 18.0f;
    private const float CameraTargetHeight = 0.6f;

    // Opposite throttle below this forward speed ( metres per second ) reverses instead of braking.
    private const float ReverseThreshold = 0.1f;
    private const float KilometresPerHourPerMetrePerSecond = 3.6f;

    private Vehicle _vehicle = null!;
    private Transform _car = null!;
    private Transform _camera = null!;
    private float _yaw = 180.0f;
    private float _pitch = -18.9246f;
    private float _distance = 8.0f;
    private float _power = 1.0f;
    private bool _follows = true;

    public Vector3 Position => _car.Position;

    public IReadOnlyList<DemoKey> Keys { get; } =
    [
        new("WASD", "Drive"),
        new("Space", "Brake"),
        new("Shift", "Handbrake"),
        new("Right mouse", "Look around"),
    ];

    /// <summary>Puts the car there, with its nose to the target.</summary>
    public void Visit(Vector3 position, Vector3 target)
    {
        float heading = MathF.Atan2(target.X - position.X, target.Z - position.Z) * Mathf.Rad2Deg;
        _vehicle.ResetPose(position, new Vector3(0, heading, 0));
        _yaw = 180.0f + heading;
    }

    private void Awake()
    {
        Actor car = Actor.Find("Car") ?? throw new InvalidOperationException("Car is missing from the demo scene.");
        _car = car.Transform!;
        _vehicle = car.GetComponent<Vehicle>() ?? throw new InvalidOperationException("Car has no Vehicle.");
        _camera = Actor.Find("Driving Camera")?.Transform ?? throw new InvalidOperationException("Driving Camera is missing from the demo scene.");

        Demo.AddControls(panel =>
        {
            panel.Slider("Drive power", 0, 1, "", () => _power, power => _power = power);
            panel.Slider("Camera distance", NearestCameraDistance, FarthestCameraDistance, "m", () => _distance, distance => _distance = distance, 0.1f);
            panel.Switch("Camera follows", () => _follows, follows => _follows = follows, Key.C);
            panel.Readout("Speed", () => $"{MathF.Abs(_vehicle.ForwardSpeed) * KilometresPerHourPerMetrePerSecond:0} km/h");
        });
        DemoVisitor.Current = this;
    }

    private void Start() => UpdateCamera();

    private void Update()
    {
        float throttle = DemoInput.Move.Y * _power;
        float steering = DemoInput.Move.X;
        float brake = Input.GetKey(Key.Space) ? 1.0f : 0.0f;
        float handBrake = Input.GetKey(Key.LeftShift) || Input.GetKey(Key.RightShift) ? 1.0f : 0.0f;
        float speed = _vehicle.ForwardSpeed;

        // Opposite throttle first stops the chassis, then drives the other way.
        // https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Tests/Vehicle/VehicleConstraintTest.cpp
        if (throttle * speed < -ReverseThreshold)
        {
            throttle = 0.0f;
            brake = 1.0f;
        }

        if (handBrake > 0.0f)
        {
            throttle = 0.0f;
        }

        _vehicle.SetInputs(throttle, steering, brake, handBrake);
    }

    // After physics moved the car.
    private void LateUpdate() => UpdateCamera();

    private void UpdateCamera()
    {
        // The game camera stays put then; editor navigation is separate.
        if (!_follows)
        {
            return;
        }

        // Mouse deltas are per frame already.
        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            Vector2 delta = Input.MouseDelta;
            _yaw = Mathf.Repeat(_yaw - delta.X * CameraYawDegreesPerPixel + 180.0f, 360.0f) - 180.0f;
            _pitch = Mathf.Clamp(_pitch - delta.Y * CameraPitchDegreesPerPixel, MinimumCameraPitch, MaximumCameraPitch);
        }

        float yaw = _yaw * Mathf.Deg2Rad;
        float pitch = _pitch * Mathf.Deg2Rad;
        Vector3 backward = new(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch));
        _camera.LocalPosition = _car.LocalPosition + Vector3.Up * CameraTargetHeight + backward * _distance;
        _camera.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    // Release the controls before Play ends.
    private void OnDestroy()
    {
        DemoVisitor.Leave(this);
        _vehicle?.SetInputs(0.0f, 0.0f, 0.0f);
    }
}
