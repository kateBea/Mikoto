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

/// <summary>Drives the vehicle that it is on, and keeps the camera at it.</summary>
/// <remarks>WASD drives, Space brakes, Shift pulls the handbrake, the right mouse button turns the camera and R puts the car back.</remarks>
[RequireComponent(typeof(Vehicle))]
public sealed class CarDriver : Behaviour
{
    private const float DegreesPerPixel = 0.16f;
    private const float LowestView = -5.0f;
    private const float HighestView = -75.0f;

    // Slower than this, the other direction drives instead of braking, in meters per second.
    private const float ReverseThreshold = 0.1f;

    [Tooltip("The camera actor that follows the car.")]
    public string CameraName = "Driving camera";

    [Tooltip("How far the camera stays behind, in meters.")]
    public float Distance = 8.0f;

    [Tooltip("The camera stays behind the car in bends. Off, only the mouse turns it.")]
    public bool TurnsWithCar;

    private Vehicle _vehicle = null!;
    private Transform _camera = null!;
    private Vector3 _start;
    private Vector3 _startAngles;
    private float _yaw;
    private float _pitch = -18.0f;

    private void Awake()
    {
        _vehicle = GetComponent<Vehicle>()!;
        _camera = Actor.Find(CameraName)?.Transform ?? throw new InvalidOperationException($"{CameraName} is missing.");
        _start = Transform.LocalPosition;
        _startAngles = Transform.LocalEulerAngles;
        _yaw = TurnsWithCar ? 0.0f : GetYawBehind();
    }

    private void Update()
    {
        float throttle = Axis(Key.S, Key.W);
        float brake = Input.GetKey(Key.Space) ? 1.0f : 0.0f;
        float handBrake = Input.GetKey(Key.LeftShift) ? 1.0f : 0.0f;

        // The other direction first stops the car, and then drives.
        if (throttle * _vehicle.ForwardSpeed < -ReverseThreshold)
        {
            throttle = 0.0f;
            brake = 1.0f;
        }

        _vehicle.SetInputs(handBrake > 0.0f ? 0.0f : throttle, Axis(Key.A, Key.D), brake, handBrake);

        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            Vector2 delta = Input.MouseDelta;
            _yaw -= delta.X * DegreesPerPixel;
            _pitch = Mathf.Clamp(_pitch - delta.Y * DegreesPerPixel, HighestView, LowestView);
        }

        if (Input.GetKeyDown(Key.R))
        {
            _vehicle.ResetPose(_start, _startAngles);
            _yaw = TurnsWithCar ? 0.0f : _startAngles.Y + 180.0f;
        }
    }

    // After physics has moved the car.
    private void LateUpdate()
    {
        float yaw = TurnsWithCar ? GetYawBehind() + _yaw : _yaw;
        float angle = yaw * Mathf.Deg2Rad;
        float pitch = _pitch * Mathf.Deg2Rad;
        Vector3 backward = new(MathF.Sin(angle) * MathF.Cos(pitch), -MathF.Sin(pitch), MathF.Cos(angle) * MathF.Cos(pitch));
        _camera.LocalPosition = Transform.LocalPosition + Vector3.Up * 0.8f + backward * Distance;
        _camera.LocalEulerAngles = new Vector3(_pitch, yaw, 0.0f);
    }

    // The camera's angle that looks at the car from behind.
    private float GetYawBehind()
    {
        Vector3 forward = Transform.Forward;
        return MathF.Atan2(forward.X, forward.Z) * Mathf.Rad2Deg + 180.0f;
    }

    private void OnDestroy() => _vehicle?.SetInputs(0.0f, 0.0f, 0.0f);

    private static float Axis(Key negative, Key positive) => (Input.GetKey(positive) ? 1.0f : 0.0f) - (Input.GetKey(negative) ? 1.0f : 0.0f);
}
