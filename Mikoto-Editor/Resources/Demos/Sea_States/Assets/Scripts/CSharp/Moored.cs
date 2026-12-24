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

/// <summary>Holds a floating body near where it starts, as a rope to an anchor does.</summary>
public sealed class Moored : Behaviour
{
    [Tooltip("Metres it may drift before the rope pulls.")]
    public float Slack = 0.6f;

    [Tooltip("Pull for each metre past the slack, in metres per second squared.")]
    public float Pull = 1.5f;

    [Tooltip("How firmly it keeps its heading.")]
    public float Heading = 0.6f;

    private Rigidbody? _body;
    private Vector3 _anchor;
    private Vector3 _forward;

    private void Start()
    {
        _body = GetComponent<Rigidbody>();
        _anchor = Transform.Position;
        _forward = Transform.Forward;
    }

    private void FixedUpdate()
    {
        if (_body is null)
        {
            return;
        }

        Vector3 away = Transform.Position - _anchor;
        away.Y = 0f;
        float stretch = away.Magnitude - Slack;

        if (stretch > 0f)
        {
            _body.AddForce(-away.Normalized * (stretch * Pull), ForceMode.Acceleration);
        }

        float turn = Vector3.Cross(Transform.Forward, _forward).Y;
        _body.AddTorque(new Vector3(0f, (turn - _body.AngularVelocity.Y) * Heading, 0f), ForceMode.Acceleration);
    }
}
