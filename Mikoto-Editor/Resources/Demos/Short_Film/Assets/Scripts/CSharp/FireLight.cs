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

/// <summary>The light of a fire: never still, and low for a moment when the door lets the wind in.</summary>
public sealed class FireLight : Behaviour
{
    private const float Unrest = 0.18f;
    private const float DraftDepth = 0.65f;
    private const float RecoverySeconds = 2.5f;

    private Light _light = null!;
    private float _power;
    private float _draft;

    private void Start()
    {
        _light = GetComponent<Light>()!;
        _power = _light.Intensity;
    }

    // Comes from the sequence: its event track is about this actor.
    private void OnSequenceEvent(string name)
    {
        if (name == "Draft")
        {
            _draft = 1;
        }
    }

    private void Update()
    {
        _draft = Mathf.MoveTowards(_draft, 0, Time.DeltaTime / RecoverySeconds);
        float time = (float)Time.Elapsed;
        float flicker = MathF.Sin(time * 9.1f) * MathF.Sin(time * 5.3f + 1) + 0.5f * MathF.Sin(time * 17.7f);
        _light.Intensity = _power * (1 + Unrest * flicker) * (1 - DraftDepth * _draft);
    }
}
