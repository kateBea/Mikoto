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

/// <summary>Walks, runs and jumps, seen through the player's eyes. Things in front can be pushed.</summary>
/// <remarks>
/// WASD moves, Shift runs, Space jumps, the right mouse button looks around, the left one pushes what is in reach and R
/// goes back to the start. It needs a CharacterController; the camera is an actor of its own.
/// </remarks>
[RequireComponent(typeof(CharacterController))]
public sealed class FirstPersonPlayer : Behaviour
{
    private const float DegreesPerPixel = 0.12f;
    private const float PitchLimit = 85.0f;

    [Tooltip("The camera actor that shows what the player sees.")]
    public string CameraName = "Player camera";

    [Tooltip("How high the eyes are above the feet, in meters.")]
    public float EyeHeight = 1.65f;

    public float WalkSpeed = 3.0f;
    public float RunSpeed = 5.5f;
    public float JumpSpeed = 4.3f;

    [Tooltip("How far the player reaches, in meters.")]
    public float Reach = 3.0f;

    [Tooltip("Meters per second that a push gives.")]
    public float PushSpeed = 5.0f;

    private CharacterController _character = null!;
    private Transform _camera = null!;
    private Vector3 _start;
    private float _startYaw;
    private float _yaw;
    private float _pitch;

    private void Awake()
    {
        _character = GetComponent<CharacterController>()!;
        _camera = Actor.Find(CameraName)?.Transform ?? throw new InvalidOperationException($"{CameraName} is missing.");
        _start = Transform.LocalPosition;
        _startYaw = _yaw = _camera.LocalEulerAngles.Y;
    }

    private void Update()
    {
        // Mouse deltas are per frame already: no time scaling.
        if (Input.IsPointerOver && Input.GetMouseButton(MouseButton.Right))
        {
            Vector2 delta = Input.MouseDelta;
            _yaw -= delta.X * DegreesPerPixel;
            _pitch = Mathf.Clamp(_pitch - delta.Y * DegreesPerPixel, -PitchLimit, PitchLimit);
        }

        // Walking follows the direction of the view, but never up or down.
        float yaw = _yaw * Mathf.Deg2Rad;
        Vector3 forward = new(-MathF.Sin(yaw), 0.0f, -MathF.Cos(yaw));
        Vector3 right = new(MathF.Cos(yaw), 0.0f, -MathF.Sin(yaw));
        Vector3 movement = right * Axis(Key.A, Key.D) + forward * Axis(Key.S, Key.W);

        if (movement.SqrMagnitude > 0.0f)
        {
            movement = movement.Normalized * (Input.GetKey(Key.LeftShift) ? RunSpeed : WalkSpeed);
        }

        bool jumps = Input.GetKeyDown(Key.Space) && _character.IsGrounded;
        _character.Move(movement, jumps ? JumpSpeed : 0.0f);

        if (Input.IsPointerOver && Input.GetMouseButtonDown(MouseButton.Left))
        {
            Push();
        }

        if (Input.GetKeyDown(Key.R))
        {
            Transform.LocalPosition = _start;
            _yaw = _startYaw;
            _pitch = 0.0f;
        }
    }

    // After physics has moved the player.
    private void LateUpdate()
    {
        _camera.LocalPosition = Transform.LocalPosition + Vector3.Up * EyeHeight;
        _camera.LocalEulerAngles = new Vector3(_pitch, _yaw, 0.0f);
    }

    private void Push()
    {
        // A camera looks the other way than what stands in front of it: down its -Z axis.
        Vector3 view = -_camera.Forward;

        // From just in front of the player's own capsule.
        if (Physics.Raycast(_camera.Position + view * 0.4f, view, out RaycastHit hit, Reach) && hit.Actor?.GetComponent<Rigidbody>() is { IsKinematic: false } body)
        {
            body.Velocity += view * PushSpeed;
        }
    }

    private static float Axis(Key negative, Key positive) => (Input.GetKey(positive) ? 1.0f : 0.0f) - (Input.GetKey(negative) ? 1.0f : 0.0f);
}
