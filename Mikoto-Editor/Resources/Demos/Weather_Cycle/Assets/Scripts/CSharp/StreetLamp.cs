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

/// <summary>A lamp that lights up when bad weather makes the day dark, and goes out in the sun.</summary>
public sealed class StreetLamp : Behaviour
{
    private const float DarkVisibility = 6000;

    private Light _light = null!;
    private float _full;
    private float _share;

    private void Start()
    {
        _light = GetComponent<Light>()!;
        _full = _light.Intensity;
        _light.Intensity = 0;
    }

    private void Update()
    {
        bool isDark = Weather.Precipitation > 1 || Weather.Visibility < DarkVisibility;
        _share = Mathf.MoveTowards(_share, isDark ? 1 : 0, Time.DeltaTime * 0.5f);
        _light.Intensity = _full * _share;
    }
}
