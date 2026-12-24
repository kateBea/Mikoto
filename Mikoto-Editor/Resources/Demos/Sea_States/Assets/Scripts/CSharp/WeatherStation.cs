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
/// Changes the weather of one tank: the keys 1 to 4 blend to a sea state over some seconds
/// ( <see cref="Water.BlendTo"/> ), 5 to a state kept as an asset, and Q and E turn its wind.
/// </summary>
public sealed class WeatherStation : Behaviour
{
    public string TankName = "Weather tank";
    public string HudName = "Sea HUD";

    [Tooltip("Relative to the project.")]
    public string AssetPath = "Assets/Seas/Old swell.mktsea";

    [Tooltip("Seconds a change takes.")]
    public float BlendSeconds = 10f;

    [Tooltip("Degrees per second.")]
    public float TurnSpeed = 30f;

    private const float RefreshSeconds = 0.2f;

    private static readonly Key[] StateKeys = [Key.Alpha1, Key.Alpha2, Key.Alpha3, Key.Alpha4];

    private Water? _tank;
    private Canvas? _hud;
    private string _state = "Breeze";
    private float _sinceRefresh;

    private void Start()
    {
        _tank = Actor.Find(TankName)?.GetComponent<Water>();
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        if (_tank is null)
        {
            return;
        }

        for (int index = 0; index < StateKeys.Length; ++index)
        {
            if (Input.GetKeyDown(StateKeys[index]))
            {
                SeaState state = (SeaState)index;
                _tank.BlendTo(state, BlendSeconds);
                _state = state.ToString();
            }
        }

        if (Input.GetKeyDown(Key.Alpha5))
        {
            _tank.BlendToAsset(AssetPath, BlendSeconds);
            _state = "Old swell";
        }

        float turn = (Input.GetKey(Key.E) ? 1f : 0f) - (Input.GetKey(Key.Q) ? 1f : 0f);

        if (turn != 0f)
        {
            _tank.WindDirection = Mathf.Repeat(_tank.WindDirection + turn * TurnSpeed * Time.DeltaTime + 180f, 360f) - 180f;
        }

        _sinceRefresh += Time.DeltaTime;

        if (_sinceRefresh >= RefreshSeconds)
        {
            _sinceRefresh = 0f;
            _hud?.SetText("State", $"Weather tank: {_state}, wind {_tank.WindSpeed:0} m/s, waves up to {_tank.WaveHeight:0.0} m");
        }
    }
}
