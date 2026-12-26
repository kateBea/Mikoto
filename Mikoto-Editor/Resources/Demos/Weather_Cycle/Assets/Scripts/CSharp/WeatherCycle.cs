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

/// <summary>Changes the weather: by choice, or by itself, one after the other.</summary>
public sealed class WeatherCycle : Behaviour
{
    private const float CentimetresPerMetre = 100;

    private static readonly WeatherPreset[] Presets =
    [
        WeatherPreset.Clear, WeatherPreset.Drizzle, WeatherPreset.Downpour, WeatherPreset.Thunderstorm, WeatherPreset.Snow, WeatherPreset.Mist, WeatherPreset.Sandstorm,
    ];

    [Tooltip("Seconds from one weather to the next.")]
    public float ChangeSeconds = 8;

    [Tooltip("Seconds each weather stays, when it changes by itself.")]
    public float StaySeconds = 30;

    private int _now;
    private bool _changesItself;
    private float _since;

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Choice("Weather", Array.ConvertAll(Presets, preset => preset.ToString()), () => _now, ChangeTo, Key.Alpha1);
        panel.Switch("Changes by itself", () => _changesItself, changes => _changesItself = changes, Key.G);
        panel.Slider("Change takes", 1, 30, "s", () => ChangeSeconds, seconds => ChangeSeconds = seconds, 1);
        panel.Readout("Rain or snow", () => $"{Weather.Precipitation:0.0} mm/h at {Weather.Temperature:0} °C");
        panel.Readout("Ground", () => $"wet {Weather.Wetness:0%}, puddles {Weather.Puddles:0%}, snow {Weather.SnowDepth * CentimetresPerMetre:0} cm");
        panel.Readout("Above you", ReadShelter);
    });

    private void Update()
    {
        _since += Time.DeltaTime;

        if (_changesItself && _since >= ChangeSeconds + StaySeconds)
        {
            ChangeTo((_now + 1) % Presets.Length);
        }
    }

    private void ChangeTo(int weather)
    {
        _now = weather;
        _since = 0;
        Weather.TransitionTo(Presets[weather], ChangeSeconds);
    }

    private static string ReadShelter() =>
        DemoVisitor.Current is { } visitor && Weather.IsSheltered(visitor.Position + Vector3.Up * 2) ? "a roof: you stay dry" : "the sky";
}
