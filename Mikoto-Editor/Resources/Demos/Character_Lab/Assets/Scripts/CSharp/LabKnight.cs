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
/// A knight to shoot at. Its Ragdoll is Powered: physics follows the animation, so a hit pushes the
/// part it meets and the knight recovers by itself. After a few hits it goes Limp, falls, lies for a
/// moment and gets up where it fell. It plays the hero's graph with the hero's clips.
/// </summary>
[RequireComponent(typeof(Ragdoll))]
public sealed class LabKnight : Behaviour
{
    public int Hits = 3;

    [Tooltip("Follows the animation this strongly right after a hit, and fully again after Recovery seconds.")]
    [Range(0f, 1f)]
    public float StruckStrength = 0.2f;
    public float Recovery = 0.8f;

    [Tooltip("Seconds it lies still before it gets up.")]
    public float LiesFor = 1.5f;

    [Tooltip("Seconds the get-up clip takes.")]
    public float RisesIn = 2.4f;

    [Tooltip("Metres it walks to and fro; 0 stands at its post.")]
    public float Patrol;
    public float WalkSpeed = 1.2f;

    [Tooltip("Cheers when this one falls.")]
    public string OnlookerName = "Barbarian";

    private const float Near = 0.15f;
    private const float TurnSpeed = 240f;
    private const float FallFactor = 3f;

    private Ragdoll _ragdoll = null!;
    private Animator _animator = null!;
    private Vector3 _post;
    private float _facing;
    private bool _out;
    private int _hits;
    private float _lies;
    private float _rises;

    private void Awake()
    {
        _ragdoll = GetComponent<Ragdoll>()!;
        _animator = GetComponent<Animator>()!;
        _post = Transform.Position;
        _facing = Transform.LocalEulerAngles.Y;
    }

    public void Hit(Vector3 point, Vector3 impulse)
    {
        bool stands = _ragdoll.Mode == RagdollMode.Powered;

        if (stands && ++_hits >= Hits)
        {
            _ragdoll.Mode = RagdollMode.Limp;
            _ragdoll.AddImpulse(point, impulse * FallFactor);
            _lies = 0f;
            Actor.Find(OnlookerName)?.GetComponent<LabOnlooker>()?.Cheer();
            return;
        }

        _ragdoll.SetPartStrength("UpperBody", StruckStrength, Recovery);
        _ragdoll.AddImpulse(point, impulse);
    }

    private void Update()
    {
        switch (_ragdoll.Mode)
        {
            case RagdollMode.Limp:
                Lie();
                break;
            case RagdollMode.Animated:
                Rise();
                break;
            default:
                WalkTo(Patrol > 0f && _out ? _post + new Vector3(Patrol, 0f, 0f) : _post);
                break;
        }
    }

    private void Lie()
    {
        _lies = _ragdoll.IsResting ? _lies + Time.DeltaTime : 0f;

        if (_lies >= LiesFor)
        {
            _hits = 0;
            _rises = 0f;
            _ragdoll.GetUp(0.5f);
        }
    }

    private void Rise()
    {
        _rises += Time.DeltaTime;

        if (_rises >= RisesIn)
        {
            _ragdoll.Mode = RagdollMode.Powered;
        }
    }

    private void WalkTo(Vector3 place)
    {
        Vector3 way = place - Transform.Position;
        way.Y = 0f;
        bool arrived = way.Magnitude < Near;
        _out ^= arrived && Patrol > 0f;

        float heading = arrived ? _facing : MathF.Atan2(way.X, way.Z) * Mathf.Rad2Deg;
        Vector3 angles = Transform.LocalEulerAngles;
        float turn = Mathf.DeltaAngle(angles.Y, heading);
        float most = TurnSpeed * Time.DeltaTime;
        angles.Y += Mathf.Clamp(turn, -most, most);
        Transform.LocalEulerAngles = angles;

        // Slower while it turns, so it doesn't skid around the corner.
        float speed = arrived ? 0f : WalkSpeed * Mathf.Max(MathF.Cos(turn * Mathf.Deg2Rad), 0f);
        Transform.Position += way.Normalized * Mathf.Min(speed * Time.DeltaTime, way.Magnitude);
        _animator.SetFloat("Forward", speed, 0.15f);
    }
}
