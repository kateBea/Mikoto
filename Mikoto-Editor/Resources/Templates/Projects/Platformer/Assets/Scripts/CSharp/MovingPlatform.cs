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

/// <summary>Glides to a second place and back. Its body has to be kinematic, so that it carries whoever stands on it.</summary>
public sealed class MovingPlatform : Behaviour
{
    [Tooltip("Where it goes, from where it starts, in meters.")]
    public Vector3 Offset = new(0.0f, 0.0f, 5.0f);

    [Tooltip("Seconds there and back.")]
    public float Period = 6.0f;

    private Vector3 _start;
    private float _time;

    private void Start() => _start = Transform.Position;

    private void Update()
    {
        _time += Time.DeltaTime;

        // Slow at both ends, fastest in between.
        float blend = 0.5f - 0.5f * MathF.Cos(2.0f * MathF.PI * _time / Period);
        Transform.Position = _start + Offset * blend;
    }
}
