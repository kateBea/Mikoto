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

/// <summary>Turns a crank. The hand on its handle follows because the rig's RightHand goal is tied to it.</summary>
public sealed class LabCrank : Behaviour
{
    [Tooltip("Degrees per second.")]
    public float Speed = 110f;

    private float _angle;

    private void Update()
    {
        _angle = Mathf.Repeat(_angle + Speed * Time.DeltaTime, 360f);
        Transform.LocalRotation = Quaternion.AngleAxis(_angle, Vector3.Right);
    }
}
