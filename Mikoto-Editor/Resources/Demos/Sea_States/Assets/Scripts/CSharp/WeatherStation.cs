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

/// <summary>
/// Changes the weather of one tank: to a sea state over some seconds ( <see cref="Water.BlendTo"/> ), or to one kept as an
/// asset. Q and E turn its wind.
/// </summary>
public sealed class WeatherStation : Behaviour
{
    public string TankName = "Weather tank";

    [Tooltip("Relative to the project.")]
    public string AssetPath = "Assets/Seas/Old swell.mktsea";

    [Tooltip("Seconds a change takes.")]
    public float BlendSeconds = 10f;

    [Tooltip("Degrees per second.")]
    public float TurnSpeed = 30f;

    private static readonly string[] Weathers = ["Calm", "Breeze", "Rough", "Storm", "Old swell"];

    private Water? _tank;
    private int _weather = 1;

    private void Awake()
    {
        Demo.AddControls(panel =>
        {
            panel.Choice("Weather", Weathers, () => _weather, Blend, Key.Alpha1);
            panel.Slider("Wind from", -180, 180, "°", () => _tank?.WindDirection ?? 0, angle => Turn(angle - (_tank?.WindDirection ?? 0)), 1);
            panel.Readout("Wind", () => $"{_tank?.WindSpeed ?? 0:0} m/s");
            panel.Readout("Waves", () => $"up to {_tank?.WaveHeight ?? 0:0.0} m");
        });
        Demo.AddKey("Q E", "Turn the wind");
    }

    private void Start()
    {
        _tank = Actor.Find(TankName)?.GetComponent<Water>();
    }

    private void Update()
    {
        float turn = (Input.GetKey(Key.E) ? 1f : 0f) - (Input.GetKey(Key.Q) ? 1f : 0f);

        if (turn != 0f)
        {
            Turn(turn * TurnSpeed * Time.DeltaTime);
        }
    }

    private void Turn(float degrees)
    {
        if (_tank is not null)
        {
            _tank.WindDirection = Mathf.Repeat(_tank.WindDirection + degrees + 180f, 360f) - 180f;
        }
    }

    private void Blend(int weather)
    {
        _weather = weather;

        // The last one is an asset, the others are the engine's own.
        if (weather == Weathers.Length - 1)
        {
            _tank?.BlendToAsset(AssetPath, BlendSeconds);
        }
        else
        {
            _tank?.BlendTo((SeaState)weather, BlendSeconds);
        }
    }
}
