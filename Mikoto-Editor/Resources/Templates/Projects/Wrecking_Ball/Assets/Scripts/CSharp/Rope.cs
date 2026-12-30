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

/// <summary>Draws a rope: stretches this cylinder from a fixed point to an actor.</summary>
public sealed class Rope : Behaviour
{
    // The cylinder that comes with Mikoto is 4 m high at a scale of 1.
    private const float MeshHeight = 4.0f;

    [Tooltip("Where the rope hangs from.")]
    public Vector3 Anchor;

    [Tooltip("The name of the actor at its other end.")]
    public string EndName = "Wrecking ball";

    private Transform _end = null!;

    private void Awake() => _end = Actor.Find(EndName)?.Transform ?? throw new InvalidOperationException($"{EndName} is missing.");

    // After physics has moved the actor.
    private void LateUpdate()
    {
        Vector3 along = _end.Position - Anchor;
        Transform.Position = Anchor + along * 0.5f;
        Transform.Rotation = Quaternion.FromToRotation(Vector3.Up, along.Normalized);
        Vector3 scale = Transform.LocalScale;
        scale.Y = along.Magnitude / MeshHeight;
        Transform.LocalScale = scale;
    }
}
