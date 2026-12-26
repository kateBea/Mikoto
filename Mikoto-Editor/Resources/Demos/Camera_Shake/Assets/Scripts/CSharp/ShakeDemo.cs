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
/// The camera's controls: light, firm and heavy jolts with CameraShake.Play, and one that stops every shake
/// ( "From scripts" ). Z and C roll the view through the spring arm's Roll, X
/// levels it ( "Roll" ). Inside the crooked room the roll also follows the room's tilt, by
/// how squarely the camera looks down the room, so the room looks level and the world doesn't.
/// </summary>
[RequireComponent(typeof(SpringArm))]
public sealed class ShakeDemo : Behaviour
{
    [Header("Jolts ( intensity, seconds )")]
    public Vector2 Light = new(0.5f, 0.3f);
    public Vector2 Firm = new(1f, 0.5f);
    public Vector2 Heavy = new(2.5f, 1.2f);

    [Header("Roll")]
    public Key RollLeftKey = Key.Z;
    public Key RollRightKey = Key.C;
    public Key LevelKey = Key.X;

    [Tooltip("Degrees a second while Z or C is held.")]
    public float RollSpeed = 60f;

    [Tooltip("Seconds the view takes to settle on a new roll.")]
    public float RollSmoothTime = 0.25f;

    [Header("Crooked room")]
    public string RoomName = "Crooked room";

    [Tooltip("The room's tilt about the Z axis in degrees, as its transform has it.")]
    public float RoomTilt = 18f;

    public float RoomHalfWidth = 3f;
    public float RoomHalfDepth = 5f;

    // The spring arm's Roll range.
    private const float RollLimit = 180f;

    private SpringArm _arm = null!;
    private Actor? _player;
    private Actor? _room;
    private float _manualRoll;
    private float _rollVelocity;

    private void Awake()
    {
        Demo.AddControls(panel =>
        {
            panel.Button("Light jolt", () => CameraShake.Play(Light.X, Light.Y), Key.Alpha1);
            panel.Button("Firm jolt", () => CameraShake.Play(Firm.X, Firm.Y), Key.Alpha2);
            panel.Button("Heavy jolt", () => CameraShake.Play(Heavy.X, Heavy.Y), Key.Alpha3);
            panel.Button("Stop every shake", CameraShake.StopAll, Key.Alpha0);
            panel.Slider("Roll", -RollLimit, RollLimit, "°", () => _manualRoll, value => _manualRoll = value, 1);
            panel.Button("Level the view", () => _manualRoll = 0f, LevelKey);
        }, 1);
        Demo.AddKey("Z C", "Roll");
    }

    private void Start()
    {
        _arm = GetComponent<SpringArm>()!;
        _player = Actor.FindWithTag("Player");
        _room = Actor.Find(RoomName);
    }

    private void Update() => Roll();

    private void Roll()
    {
        float dt = Time.DeltaTime;

        if (Input.GetKey(RollLeftKey))
        {
            _manualRoll -= RollSpeed * dt;
        }

        if (Input.GetKey(RollRightKey))
        {
            _manualRoll += RollSpeed * dt;
        }

        _manualRoll = Mathf.DeltaAngle(0f, _manualRoll);
        float roomRoll = RoomRoll();
        float target = Mathf.Clamp(_manualRoll + roomRoll, -RollLimit, RollLimit);
        _arm.Roll = Mathf.SmoothDamp(_arm.Roll, target, ref _rollVelocity, RollSmoothTime, dt);
    }

    // A room turned by RoomTilt about Z looks level from a camera turned the same way: a roll of
    // -RoomTilt looking down -Z ( a positive roll leans the view right, the other way about Z ),
    // +RoomTilt looking down +Z, and none looking across the room, where its tilt is a lean.
    private float RoomRoll()
    {
        if (_player is null || _room is null)
        {
            return 0f;
        }

        Vector3 local = _player.Transform!.Position - _room.Transform!.Position;

        if (MathF.Abs(local.X) > RoomHalfWidth || MathF.Abs(local.Z) > RoomHalfDepth)
        {
            return 0f;
        }

        Vector3 look = _player.Transform.Position - Transform!.Position;
        look.Y = 0f;
        float length = look.Magnitude;
        float alongRoom = length > Mathf.Epsilon ? -look.Z / length : 0f;
        return -RoomTilt * alongRoom;
    }
}
