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
/// Something that goes down the river: the water carries it ( buoyancy takes the current along ), and
/// at the end, or when it is stranded, it starts again from further up.
/// </summary>
public sealed class Drift : Behaviour
{
    public string RiverName = "River";

    [Tooltip("Where it starts, as a place on the river's spline.")]
    public float StartPlace = 5f;

    [Tooltip("Where it starts again.")]
    public float EndPlace = 24f;

    [Tooltip("Metres to either side of the middle.")]
    public float StartSpread = 1.2f;

    [Tooltip("How firmly it turns its front downstream; 0 lets it tumble.")]
    public float Steering = 0f;

    [Tooltip("Seconds without getting anywhere before it starts again.")]
    public float Patience = 12f;

    // A place this near is no progress, and a start is this far over the water.
    private const float SmallestProgress = 0.02f;
    private const float StartHeight = 0.4f;

    private readonly Random _random = new(38);
    private Spline? _river;
    private Rigidbody? _body;
    private float _furthest;
    private float _waited;

    private void Start()
    {
        _river = Actor.Find(RiverName)?.GetComponent<Spline>();
        _body = GetComponent<Rigidbody>();
        _furthest = _river?.FindNearest(Transform.Position) ?? 0f;
    }

    private void FixedUpdate()
    {
        if (_river is null || _body is null)
        {
            return;
        }

        float place = _river.FindNearest(Transform.Position);

        if (place > _furthest + SmallestProgress)
        {
            _furthest = place;
            _waited = 0f;
        }

        _waited += Time.FixedDeltaTime;

        if (place >= EndPlace || _waited > Patience)
        {
            Restart();
            return;
        }

        if (Steering > 0f && Water.Sample(Transform.Position + Transform.Forward * 3f, out WaterSample ahead) && ahead.Flow.Magnitude > 0.1f)
        {
            float turn = Vector3.Cross(Transform.Forward, ahead.Flow.Normalized).Y;
            _body.AddTorque(new Vector3(0f, turn * Steering, 0f), ForceMode.Acceleration);
        }
    }

    private void Restart()
    {
        Vector3 along = _river!.GetDirection(StartPlace);
        Vector3 across = new Vector3(-along.Z, 0f, along.X).Normalized;
        float side = ((float)_random.NextDouble() * 2f - 1f) * StartSpread;

        Transform.Position = _river.GetPosition(StartPlace) + across * side + Vector3.Up * StartHeight;
        _body!.Velocity = Vector3.Zero;
        _body.AngularVelocity = Vector3.Zero;
        _furthest = StartPlace;
        _waited = 0f;
    }
}
