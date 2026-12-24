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
/// Moves its actor from where it starts by <see cref="Step"/> and back, waiting at both ends: the
/// guards on patrol and the crane's crate.
/// </summary>
public sealed class BackAndForth : Behaviour
{
    [Tooltip("From the start to the far end, in metres.")]
    public Vector3 Step = new(6f, 0f, 0f);

    [Tooltip("Metres per second.")]
    public float Speed = 1.4f;

    [Tooltip("Seconds at each end.")]
    public float Wait = 1.5f;

    [Tooltip("Turn towards the way it goes, as someone walking does.")]
    public bool FaceForward = true;

    [Tooltip("Degrees per second.")]
    public float TurnSpeed = 220f;

    private Vector3 _start;
    private Animator? _animator;
    private float _waited;
    private float _yaw;
    private bool _returning;
    private bool _walking = true;

    private void Start()
    {
        _start = Transform.Position;
        _yaw = Transform.EulerAngles.Y;
        _animator = GetComponent<Animator>();
    }

    private void Update()
    {
        Vector3 target = _returning ? _start : _start + Step;
        Vector3 way = target - Transform.Position;
        bool arrived = way.Magnitude < 0.01f;

        SetWalking(!arrived);

        if (arrived)
        {
            _waited += Time.DeltaTime;

            if (_waited >= Wait)
            {
                _waited = 0f;
                _returning = !_returning;
            }

            return;
        }

        if (FaceForward)
        {
            float turn = Mathf.DeltaAngle(_yaw, Mathf.Atan2(way.X, way.Z) * Mathf.Rad2Deg);
            _yaw += Mathf.MoveTowards(0f, turn, TurnSpeed * Time.DeltaTime);
            Transform.Rotation = Quaternion.Euler(0f, _yaw, 0f);
        }

        Transform.Position = Vector3.MoveTowards(Transform.Position, target, Speed * Time.DeltaTime);
    }

    private void SetWalking(bool walking)
    {
        if (_animator is null || walking == _walking)
        {
            return;
        }

        _walking = walking;
        _animator.CrossFade(walking ? "Walking" : "Idle", 0.25f);
    }
}
