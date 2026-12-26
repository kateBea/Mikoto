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

/// <summary>Turns the sun: how high it stands, and where.</summary>
public sealed class SunDial : Behaviour
{
    private const float LowestHeight = 2;
    private const float HighestHeight = 88;

    [Tooltip("Degrees above the horizon.")]
    public float Height = 45;

    [Tooltip("Degrees around, from the north.")]
    public float Heading = 150;

    private Light _light = null!;

    private void Awake()
    {
        _light = GetComponent<Light>()!;
        Turn();

        Demo.AddControls(panel =>
        {
            panel.Slider("Sun's height", LowestHeight, HighestHeight, "°", () => Height, height => { Height = height; Turn(); }, 1);
            panel.Slider("Sun's heading", 0, 360, "°", () => Heading, heading => { Heading = heading; Turn(); }, 1);
        }, 5);
    }

    private void Turn()
    {
        float height = Height * Mathf.Deg2Rad;
        float heading = Heading * Mathf.Deg2Rad;
        _light.Direction = new Vector3(-MathF.Sin(heading) * MathF.Cos(height), -MathF.Sin(height), -MathF.Cos(heading) * MathF.Cos(height));
    }
}
