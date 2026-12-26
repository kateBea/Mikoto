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

/// <summary>Turns an actor evenly around one of its axes.</summary>
public sealed class Spin : Behaviour
{
    [Tooltip("Degrees per second around X, Y and Z.")]
    public Vector3 Speed = new(0, 0, 45);

    /// <summary>Whether anything with this script moves.</summary>
    public static bool Moves { get; set; } = true;

    private void Awake() => Moves = true;

    private void Update()
    {
        if (Moves)
        {
            Transform.Rotate(Speed * Time.DeltaTime);
        }
    }
}
