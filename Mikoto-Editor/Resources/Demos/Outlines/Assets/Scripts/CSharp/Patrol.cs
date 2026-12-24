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

/// <summary>Station 4. Walks between two points, facing where it goes.</summary>
public sealed class Patrol : Behaviour
{
    // This close to the end counts as there, in metres.
    private const float ArriveDistance = 0.05f;

    public Vector3 From;
    public Vector3 To;

    [Tooltip("Metres per second.")]
    public float Speed = 1.4f;

    private bool _returning;

    private void Update()
    {
        Vector3 end = _returning ? From : To;
        Vector3 left = end - Transform.Position;
        float distance = left.Magnitude;

        if (distance < ArriveDistance)
        {
            _returning = !_returning;
            return;
        }

        Transform.Position += left / distance * Mathf.Min(Speed * Time.DeltaTime, distance);
        Transform.LookAt(end);
    }
}
