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
/// A first-person camera that walks at a fixed height: WASD walks, the arrow keys look,
/// Shift sprints and R returns to the start. It moves the transform directly, without
/// collisions; a CharacterController gives collisions and jumping ( see ThirdPersonPlayer ).
/// </summary>
/// <remarks>Put it on a root actor with the main Camera. A camera looks down its -Z axis.</remarks>
public sealed class FirstPersonCamera : Behaviour
{
    private const float PitchLimit = 89.0f;
    private const float MaxStep = 0.1f;

    [Tooltip("Metres per second.")]
    public float WalkSpeed = 3.5f;
    public float SprintMultiplier = 1.8f;

    [Tooltip("Degrees per second.")]
    public float LookSpeed = 90.0f;

    private Vector3 _startPosition;
    private Vector3 _startAngles;
    private float _pitch;
    private float _yaw;

    private void Start()
    {
        _startPosition = Transform.LocalPosition;
        _startAngles = Transform.LocalEulerAngles;
        ResetView();
        Debug.Log("First-person camera: WASD walk, arrows look, Shift sprint, R reset.");
    }

    private void Update()
    {
        // A stalled frame must not throw the camera far away.
        float dt = MathF.Min(Time.DeltaTime, MaxStep);

        if (Input.GetKeyDown(Key.R))
        {
            ResetView();
        }

        _yaw = Mathf.Repeat(_yaw - Axis(Key.LeftArrow, Key.RightArrow) * LookSpeed * dt + 180.0f, 360.0f) - 180.0f;
        _pitch = Mathf.Clamp(_pitch + Axis(Key.DownArrow, Key.UpArrow) * LookSpeed * dt, -PitchLimit, PitchLimit);
        Transform.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);

        // Walking follows the yaw only: looking down must not slow the walk or sink the camera.
        float yaw = _yaw * Mathf.Deg2Rad;
        Vector3 forward = new(-MathF.Sin(yaw), 0.0f, -MathF.Cos(yaw));
        Vector3 right = new(MathF.Cos(yaw), 0.0f, -MathF.Sin(yaw));
        Vector3 movement = forward * Axis(Key.S, Key.W) + right * Axis(Key.A, Key.D);

        if (movement.SqrMagnitude > 0.0f)
        {
            float speed = Input.GetKey(Key.LeftShift) || Input.GetKey(Key.RightShift) ? WalkSpeed * SprintMultiplier : WalkSpeed;
            Vector3 position = Transform.LocalPosition + movement.Normalized * (speed * dt);
            position.Y = _startPosition.Y;
            Transform.LocalPosition = position;
        }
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
