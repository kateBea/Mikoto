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

/// <summary>Lets a lamp flicker like a fire.</summary>
public sealed class Flicker : Behaviour
{
    private Light _light = null!;
    private float _brightness;

    private void Start()
    {
        _light = GetComponent<Light>()!;
        _brightness = _light.Intensity;
    }

    private void Update()
    {
        float time = (float)Time.Elapsed;
        float flicker = MathF.Sin(time * 11) * 0.5f + MathF.Sin(time * 17.3f + 1) * 0.3f + MathF.Sin(time * 29.1f + 2) * 0.2f;
        _light.Intensity = _brightness * (1 + 0.25f * flicker);
    }
}
