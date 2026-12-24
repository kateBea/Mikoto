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
/// Rides the waves without physics: every frame it asks the water where its surface is
/// ( <see cref="Water.Sample"/> ), and stands on it.
/// </summary>
public sealed class Buoy : Behaviour
{
    [Tooltip("How quickly it follows; a heavy buoy is slow and cuts through small waves.")]
    public float Quickness = 6f;

    [Tooltip("How far it leans with the water: 0 stands straight, 1 lies flat on it.")]
    [Range(0f, 1f)]
    public float Lean = 0.7f;

    private void Update()
    {
        if (!Water.Sample(Transform.Position, out WaterSample surface))
        {
            return;
        }

        float share = 1f - MathF.Exp(-Quickness * Time.DeltaTime);
        Vector3 position = Transform.Position;
        position.Y = Mathf.Lerp(position.Y, surface.Point.Y, share);
        Transform.Position = position;

        Vector3 up = Vector3.Lerp(Vector3.Up, surface.Normal, Lean).Normalized;
        Transform.Rotation = Quaternion.Slerp(Transform.Rotation, Quaternion.FromToRotation(Vector3.Up, up), share);
    }
}
