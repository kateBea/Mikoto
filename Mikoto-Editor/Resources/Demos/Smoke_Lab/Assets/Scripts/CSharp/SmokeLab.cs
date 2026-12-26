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

/// <summary>The lab's controls: the explosion, and how the fire and the smoke behave.</summary>
public sealed class SmokeLab : Behaviour
{
    private const float BlastRadius = 0.7f;
    private const float BlastSpeed = 16;

    private Smoke _fire = null!;
    private Smoke _explosion = null!;
    private Smoke[] _all = [];

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Button("Blow it up", Explode, Key.E);
        panel.Slider("Fire", 0, 20, "", () => _fire.Fire, brightness => _fire.Fire = brightness, 0.5f);
        panel.Slider("Turbulence", 0, 6, "", () => _fire.Turbulence, SetTurbulence, 0.1f);
        panel.Switch("Time stands still", () => _all[0].IsPaused, SetPaused);
    });

    private void Start()
    {
        _all = [.. new[] { "Campfire", "Explosion", "Chimney smoke", "Steam", "Blown smoke" }.Select(Find)];
        _fire = _all[0];
        _explosion = _all[1];
    }

    private void Explode()
    {
        Vector3 barrel = _explosion.Transform.Position - Vector3.Up * 2.6f;
        _explosion.Burst(barrel, BlastRadius, BlastSpeed);
    }

    private void SetTurbulence(float turbulence)
    {
        foreach (Smoke smoke in _all)
        {
            smoke.Turbulence = turbulence;
        }
    }

    private void SetPaused(bool paused)
    {
        foreach (Smoke smoke in _all)
        {
            smoke.IsPaused = paused;
        }
    }

    private static Smoke Find(string name) => Actor.Find(name)?.GetComponent<Smoke>() ?? throw new InvalidOperationException($"No smoke on {name}.");
}
