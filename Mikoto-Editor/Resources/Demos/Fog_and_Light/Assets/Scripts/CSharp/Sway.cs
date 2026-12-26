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

/// <summary>Swings a spotlight from side to side.</summary>
public sealed class Sway : Behaviour
{
    [Tooltip("Degrees to each side.")]
    public float Angle = 25;

    [Tooltip("For there and back.")]
    public float Seconds = 8;

    [Tooltip("Where in the swing it starts, from 0 to 1.")]
    public float Phase;

    private static bool s_moves;
    private float _time;

    private void Awake()
    {
        _time = Phase * Seconds;

        if (Phase == 0)
        {
            s_moves = true;
            Demo.AddControls(panel => panel.Switch("Spotlights turn", () => s_moves, moves => s_moves = moves, Key.G));
        }
    }

    private void Update()
    {
        if (s_moves)
        {
            _time += Time.DeltaTime;
        }

        float angle = MathF.Sin(_time / Seconds * MathF.Tau) * Angle;
        Transform.LocalEulerAngles = new Vector3(0, 0, angle);
    }
}
