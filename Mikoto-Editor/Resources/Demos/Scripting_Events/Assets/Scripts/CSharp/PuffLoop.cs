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
/// Station 5. A burst of particles that starts again somewhere else once its last particle is
/// gone.
/// </summary>
public sealed class PuffLoop : Behaviour
{
    [Tooltip("How far from its first place it may jump, in metres.")]
    public float Radius = 1.2f;

    private Vector3 _center;
    private float _angle;

    // The golden angle: every jump lands far from the ones before.
    private const float AngleStep = 137.5f;

    private void Start()
    {
        _center = Transform.Position;
    }

    private void OnParticleSystemStopped()
    {
        EventLog.Write($"{Actor.Name}: OnParticleSystemStopped");
        _angle = (_angle + AngleStep) % 360.0f;
        float radians = _angle * Mathf.Deg2Rad;
        Transform.Position = _center + new Vector3(Mathf.Cos(radians), 0.0f, Mathf.Sin(radians)) * Radius;
        GetComponent<ParticleSystem>()!.Restart();
    }
}
