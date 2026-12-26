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

/// <summary>A white lamp whose color follows the lab's color temperature.</summary>
public sealed class WarmLight : Behaviour
{
    private const float Coldest = 10000;
    private const float Warmest = 1800;

    // An old light bulb's.
    private static float s_kelvin = 2700;
    private static WarmLight? s_first;

    private Light _light = null!;
    private float _shown;

    private void Awake()
    {
        _light = GetComponent<Light>()!;

        if (s_first is null)
        {
            s_first = this;
            s_kelvin = 2700;
            Demo.AddControls(panel => panel.Slider("Warmth", Warmest, Coldest, "K", () => s_kelvin, kelvin => s_kelvin = kelvin, 100));
        }
    }

    private void OnDestroy()
    {
        if (ReferenceEquals(s_first, this))
        {
            s_first = null;
        }
    }

    private void Update()
    {
        if (_shown == s_kelvin)
        {
            return;
        }

        _shown = s_kelvin;
        _light.Color = FromKelvin(s_kelvin);
    }

    /// <summary>The color of a glowing body, in linear light and with its strongest part at 1.</summary>
    /// <remarks>B. Lindbloom's chromaticity of daylight and Kim et al.'s of warmer bodies would do as well; this is Tanner Helland's fit:
    /// https://tannerhelland.com/2012/09/18/convert-temperature-rgb-algorithm-code.html</remarks>
    private static Color FromKelvin(float kelvin)
    {
        float t = kelvin / 100;
        float red = t <= 66 ? 255 : 329.698727446f * MathF.Pow(t - 60, -0.1332047592f);
        float green = t <= 66 ? 99.4708025861f * MathF.Log(t) - 161.1195681661f : 288.1221695283f * MathF.Pow(t - 60, -0.0755148492f);
        float blue = t >= 66 ? 255 : t <= 19 ? 0 : 138.5177312231f * MathF.Log(t - 10) - 305.0447927307f;
        return new Color(ToLinear(red), ToLinear(green), ToLinear(blue), 1);
    }

    private static float ToLinear(float encoded) => MathF.Pow(Mathf.Clamp01(encoded / 255), 2.2f);
}
