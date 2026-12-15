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

/// <summary>Drives the car and updates its follow camera and the controls canvas.</summary>
/// <remarks>
/// On the controls canvas. WASD drives, Space brakes, Shift pulls the handbrake and a right-mouse
/// drag orbits the camera; the canvas sets follow, camera distance and drive power. Car and
/// Driving Camera are root actors.
/// </remarks>
[RequireComponent(typeof(Canvas))]
public sealed class CarDemo : Behaviour
{
    private const float CameraYawDegreesPerPixel = 0.16f;
    private const float CameraPitchDegreesPerPixel = 0.12f;
    private const float MinimumCameraPitch = -75.0f;
    private const float MaximumCameraPitch = -5.0f;

    // The camera distance slider spans this range, and the camera looks this high above the car.
    private const float NearestCameraDistance = 4.0f;
    private const float CameraDistanceRange = 14.0f;
    private const float CameraTargetHeight = 0.6f;

    // Opposite throttle below this forward speed ( metres per second ) reverses instead of braking.
    private const float ReverseThreshold = 0.1f;
    private const float KilometresPerHourPerMetrePerSecond = 3.6f;

    // The canvas elements, by the names the editor gave them.
    private const string FollowElement = "Follow car";
    private const string DistanceElement = "Camera distance";
    private const string PowerElement = "Drive power";
    private const string SpeedElement = "Speed";

    private Canvas _canvas = null!;
    private Vehicle _vehicle = null!;
    private Transform _car = null!;
    private Transform _camera = null!;
    private float _yaw = 180.0f;
    private float _pitch = -18.9246f;

    private void Awake()
    {
        Actor car = Actor.Find("Car") ?? throw new InvalidOperationException("Car is missing from the demo scene.");
        _car = car.Transform!;
        _vehicle = car.GetComponent<Vehicle>() ?? throw new InvalidOperationException("Car has no Vehicle.");
        _camera = Actor.Find("Driving Camera")?.Transform ?? throw new InvalidOperationException("Driving Camera is missing from the demo scene.");
        _canvas = GetComponent<Canvas>()!;
    }

    private void Start() => UpdateCamera();

    private void Update()
    {
        float throttle = Axis(Key.S, Key.W) * _canvas.GetValue(PowerElement);
        float steering = Axis(Key.A, Key.D);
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
        _canvas.SetText(SpeedElement, $"Speed: {MathF.Abs(speed) * KilometresPerHourPerMetrePerSecond:0} km/h");
    }

    // After physics moved the car.
    private void LateUpdate() => UpdateCamera();

    private void UpdateCamera()
    {
        bool following = _canvas.GetValue(FollowElement) >= 0.5f;

        // Right-drag leaves the left button to the HUD; mouse deltas are per frame already.
        if (following && Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            Vector2 delta = Input.MouseDelta;
            _yaw = Mathf.Repeat(_yaw - delta.X * CameraYawDegreesPerPixel + 180.0f, 360.0f) - 180.0f;
            _pitch = Mathf.Clamp(_pitch - delta.Y * CameraPitchDegreesPerPixel, MinimumCameraPitch, MaximumCameraPitch);
        }

        // Without follow the game camera stays put; editor navigation is separate.
        if (!following)
        {
            return;
        }

        float yaw = _yaw * Mathf.Deg2Rad;
        float pitch = _pitch * Mathf.Deg2Rad;
        float distance = NearestCameraDistance + _canvas.GetValue(DistanceElement) * CameraDistanceRange;
        Vector3 backward = new(MathF.Sin(yaw) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(yaw) * MathF.Cos(pitch));
        _camera.LocalPosition = _car.LocalPosition + Vector3.Up * CameraTargetHeight + backward * distance;
        _camera.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    // Release the controls before Play ends.
    private void OnDestroy() => _vehicle?.SetInputs(0.0f, 0.0f, 0.0f);

    private static float Axis(Key negative, Key positive) => (Input.GetKey(positive) ? 1.0f : 0.0f) - (Input.GetKey(negative) ? 1.0f : 0.0f);
}
