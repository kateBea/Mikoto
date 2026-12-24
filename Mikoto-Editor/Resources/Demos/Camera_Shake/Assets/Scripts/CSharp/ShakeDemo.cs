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
/// The camera's keys: 1, 2 and 3 play light, firm and heavy jolts with CameraShake.Play and
/// 0 stops every shake ( station 3 ). Z and C roll the view through the spring arm's Roll, X
/// levels it ( station 4 ). Inside the crooked room the roll also follows the room's tilt, by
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

    [Header("Scene")]
    public string HudName = "Shake HUD";

    // The spring arm's Roll range.
    private const float RollLimit = 180f;

    private SpringArm _arm = null!;
    private Actor? _player;
    private Actor? _room;
    private Canvas? _hud;
    private float _manualRoll;
    private float _rollVelocity;

    private void Start()
    {
        _arm = GetComponent<SpringArm>()!;
        _player = Actor.FindWithTag("Player");
        _room = Actor.Find(RoomName);
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        Jolt(Key.Alpha1, Light, "light");
        Jolt(Key.Alpha2, Firm, "firm");
        Jolt(Key.Alpha3, Heavy, "heavy");

        if (Input.GetKeyDown(Key.Alpha0))
        {
            CameraShake.StopAll();
            _hud?.SetText("Script", "CameraShake.StopAll(): every shake fades out");
        }

        Roll();
    }

    private void Jolt(Key key, Vector2 jolt, string name)
    {
        if (Input.GetKeyDown(key))
        {
            CameraShake.Play(jolt.X, jolt.Y);
            _hud?.SetText("Script", $"{name}: CameraShake.Play( {jolt.X:0.0}, {jolt.Y:0.0} )");
        }
    }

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

        if (Input.GetKeyDown(LevelKey))
        {
            _manualRoll = 0f;
        }

        _manualRoll = Mathf.DeltaAngle(0f, _manualRoll);
        float roomRoll = RoomRoll();
        float target = Mathf.Clamp(_manualRoll + roomRoll, -RollLimit, RollLimit);
        _arm.Roll = Mathf.SmoothDamp(_arm.Roll, target, ref _rollVelocity, RollSmoothTime, dt);

        string room = roomRoll != 0f ? $"    the crooked room adds {roomRoll:0}°" : "";
        _hud?.SetText("Roll", $"Roll: {_arm.Roll:0}°{room}");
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
