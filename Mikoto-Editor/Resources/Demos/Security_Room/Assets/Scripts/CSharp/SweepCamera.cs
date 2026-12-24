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

/// <summary>Turns a security camera slowly from side to side.</summary>
public sealed class SweepCamera : Behaviour
{
    [Tooltip("Degrees to each side.")]
    public float Angle = 25f;

    [Tooltip("Seconds for one sweep there and back.")]
    public float Period = 12f;

    private Vector3 _angles;

    private void Start()
    {
        _angles = Transform.EulerAngles;
    }

    private void Update()
    {
        float turn = Mathf.Sin((float)(Time.Elapsed / Period) * 2f * Mathf.PI) * Angle;
        Transform.EulerAngles = new Vector3(_angles.X, _angles.Y + turn, _angles.Z);
    }
}
