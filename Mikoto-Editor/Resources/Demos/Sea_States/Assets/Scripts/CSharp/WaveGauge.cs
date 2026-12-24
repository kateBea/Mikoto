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

/// <summary>Writes the height of the water at a place on its text, and the highest it was seen.</summary>
public sealed class WaveGauge : Behaviour
{
    [Tooltip("Where to look, in the world.")]
    public Vector3 Place;

    [Tooltip("The level of the still water.")]
    public float Level;

    [Tooltip("Seconds after which a highest wave is forgotten.")]
    public float Memory = 20f;

    private const float RefreshSeconds = 0.25f;

    private Text? _text;
    private float _highest;
    private float _sinceHighest;
    private float _sinceRefresh;

    private void Start()
    {
        _text = GetComponent<Text>();
    }

    private void Update()
    {
        _sinceRefresh += Time.DeltaTime;
        _sinceHighest += Time.DeltaTime;

        if (_text is null || !Water.Sample(Place, out WaterSample surface))
        {
            return;
        }

        float height = surface.Point.Y - Level;

        if (height > _highest || _sinceHighest > Memory)
        {
            _highest = height;
            _sinceHighest = 0f;
        }

        if (_sinceRefresh >= RefreshSeconds)
        {
            _sinceRefresh = 0f;
            _text.Value = $"{height:+0.0;-0.0} m\nhighest {_highest:0.0} m";
        }
    }
}
