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
/// A free-flying camera: WASD moves along the view, Q and E ( or Space ) go down and up, the
/// right mouse button or the arrow keys look around, Shift speeds up, Control slows down and R
/// returns to the start. With a gamepad: the sticks move and look, the shoulder buttons go down and up, and a pressed left
/// stick speeds up. It moves the transform directly, without collisions.
/// </summary>
/// <remarks>Put it on a root actor with the main Camera. A camera looks down its -Z axis.</remarks>
public sealed class FlyCamera : Behaviour, IDemoVisitor
{
    private const float PitchLimit = 89.0f;

    // Frame steps above this are clamped, so a stall does not throw the camera far away.
    private const float MaxStep = 0.1f;

    [Tooltip("Metres per second.")]
    public float MoveSpeed = 5.0f;
    public float BoostMultiplier = 3.0f;
    public float SlowMultiplier = 0.25f;

    [Tooltip("Degrees per pixel of mouse movement while the right button is held.")]
    public float LookSensitivity = 0.22f;

    [Tooltip("Degrees per second with the arrow keys.")]
    public float KeyLookSpeed = 90.0f;

    private Vector3 _startPosition;
    private Vector3 _startAngles;
    private float _pitch;
    private float _yaw;

    public Vector3 Position => Transform.Position;

    public IReadOnlyList<DemoKey> Keys { get; } =
    [
        new("WASD", "Fly"), new("Q E", "Down, up"), new("Shift", "Faster"), new("Right mouse", "Look around"), new("R", "Start again"),
    ];

    public void Visit(Vector3 position, Vector3 target)
    {
        Vector3 direction = (target - position).Normalized;
        Transform.LocalPosition = position;
        _pitch = MathF.Asin(Mathf.Clamp(direction.Y, -1.0f, 1.0f)) * Mathf.Rad2Deg;
        _yaw = MathF.Atan2(-direction.X, -direction.Z) * Mathf.Rad2Deg;
        Transform.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    private void Start()
    {
        _startPosition = Transform.LocalPosition;
        _startAngles = Transform.LocalEulerAngles;
        ResetView();
        DemoVisitor.Current = this;
    }

    private void OnDestroy() => DemoVisitor.Leave(this);

    private void Update()
    {
        float dt = MathF.Min(Time.DeltaTime, MaxStep);

        if (Input.GetKeyDown(Key.R))
        {
            ResetView();
        }

        Look(dt);
        Move(dt);
    }

    private void Look(float dt)
    {
        float horizontal = (Axis(Key.LeftArrow, Key.RightArrow) + DemoInput.Look.X) * KeyLookSpeed * dt;
        float vertical = (DemoInput.Look.Y - Axis(Key.DownArrow, Key.UpArrow)) * KeyLookSpeed * dt;

        // Mouse deltas are per frame already: no time scaling.
        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            horizontal += Input.MouseDelta.X * LookSensitivity;
            vertical += Input.MouseDelta.Y * LookSensitivity;
        }

        _yaw = Mathf.Repeat(_yaw - horizontal + 180.0f, 360.0f) - 180.0f;
        _pitch = Mathf.Clamp(_pitch - vertical, -PitchLimit, PitchLimit);
        Transform.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    private void Move(float dt)
    {
        float vertical = Input.GetKey(Key.Space) ? 1.0f : Axis(Key.Q, Key.E);
        vertical += (Input.GetGamepadButton(GamepadButton.RightShoulder) ? 1.0f : 0.0f) - (Input.GetGamepadButton(GamepadButton.LeftShoulder) ? 1.0f : 0.0f);
        Vector3 input = new(DemoInput.Move.X, vertical, DemoInput.Move.Y);

        if (input.SqrMagnitude == 0.0f)
        {
            return;
        }

        // Forward follows the view; up and down stay vertical.
        float yaw = _yaw * Mathf.Deg2Rad;
        float pitch = _pitch * Mathf.Deg2Rad;
        Vector3 forward = new(-MathF.Sin(yaw) * MathF.Cos(pitch), MathF.Sin(pitch), -MathF.Cos(yaw) * MathF.Cos(pitch));
        Vector3 right = new(MathF.Cos(yaw), 0.0f, -MathF.Sin(yaw));
        Vector3 movement = forward * input.Z + right * input.X + Vector3.Up * input.Y;

        float speed = MoveSpeed;

        if (Input.GetKey(Key.LeftShift) || Input.GetKey(Key.RightShift) || Input.GetGamepadButton(GamepadButton.LeftStick))
        {
            speed *= BoostMultiplier;
        }
        else if (Input.GetKey(Key.LeftControl) || Input.GetKey(Key.RightControl))
        {
            speed *= SlowMultiplier;
        }

        Transform.LocalPosition += movement.Normalized * (speed * dt);
    }

    private void ResetView()
    {
        Transform.LocalPosition = _startPosition;
        _pitch = Mathf.Clamp(Mathf.DeltaAngle(0.0f, _startAngles.X), -PitchLimit, PitchLimit);
        _yaw = Mathf.DeltaAngle(0.0f, _startAngles.Y);
        Transform.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    private static float Axis(Key negative, Key positive) => (Input.GetKey(positive) ? 1.0f : 0.0f) - (Input.GetKey(negative) ? 1.0f : 0.0f);
}
