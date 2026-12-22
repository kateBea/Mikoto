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
/// Walks between two points. The actor streams with the cell it is in, so when it wanders out of
/// range it is stored with its public fields and comes back as it was: same place, same direction,
/// same distance walked.
/// </summary>
public sealed class CellPatrol : Behaviour
{
    // This close to the end counts as there, in metres.
    private const float ArriveDistance = 0.1f;

    public Vector3 From;
    public Vector3 To;

    [Tooltip("Metres per second.")]
    public float Speed = 1.4f;

    [Tooltip("Whether it is walking back to From.")]
    public bool Returning;

    [Tooltip("Metres walked since Play started.")]
    public float Walked;

    private void Update()
    {
        Vector3 end = Returning ? From : To;
        Vector3 left = end - Transform.Position;
        float distance = left.Magnitude;

        if (distance < ArriveDistance)
        {
            Returning = !Returning;
            return;
        }

        float step = Mathf.Min(Speed * Time.DeltaTime, distance);
        Transform.Position += left / distance * step;
        Transform.LookAt(end);
        Walked += step;
    }
}
