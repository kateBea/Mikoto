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
/// Station 1, distance. Every Interval seconds a shell lands on the next impact point down the
/// range: its flash swells and fades and its CameraShakeSource plays. A source shakes the camera
/// fully within its InnerRadius and not at all past its OuterRadius, so the far impacts are
/// gentler. The HUD names the impact and its distance from the camera.
/// </summary>
public sealed class ImpactRange : Behaviour
{
    // The flash is the shared sphere: radius 1, so a scale of half a diameter spans it.
    private const float SphereRadius = 1f;

    // The flash swells over this share of FlashTime, then shrinks over the rest.
    private const float SwellShare = 0.15f;

    [Tooltip("Seconds between impacts.")]
    public float Interval = 2.5f;

    [Tooltip("Seconds a flash takes to swell and fade.")]
    public float FlashTime = 0.5f;

    [Tooltip("The flash's widest diameter, in metres.")]
    public float FlashSize = 3f;

    [Header("Scene")]
    public string ImpactPrefix = "Impact ";
    public string FlashPrefix = "Impact flash ";
    public int ImpactCount = 4;
    public string CameraName = "Orbit camera";
    public string HudName = "Shake HUD";

    private readonly List<(CameraShakeSource Source, Actor Impact, Actor Flash)> _impacts = [];
    private Actor? _camera;
    private Canvas? _hud;
    private float _timer;
    private int _next;
    private int _current = -1;
    private float _flashAge = float.MaxValue;

    private void Start()
    {
        for (int index = 1; index <= ImpactCount; ++index)
        {
            Actor? impact = Actor.Find(ImpactPrefix + index);
            Actor? flash = Actor.Find(FlashPrefix + index);
            CameraShakeSource? source = impact?.GetComponent<CameraShakeSource>();

            if (impact is not null && flash is not null && source is not null)
            {
                flash.Transform!.LocalScale = Vector3.Zero;
                _impacts.Add((source, impact, flash));
            }
        }

        _camera = Actor.Find(CameraName);
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _timer = Interval;
    }

    private void Update()
    {
        if (_impacts.Count == 0)
        {
            return;
        }

        _timer -= Time.DeltaTime;

        if (_timer <= 0f)
        {
            _timer += Interval;
            Land(_next);
            _next = (_next + 1) % _impacts.Count;
        }

        AnimateFlash();
        ShowDistance();
    }

    private void Land(int index)
    {
        if (_current >= 0)
        {
            _impacts[_current].Flash.Transform!.LocalScale = Vector3.Zero;
        }

        _current = index;
        _flashAge = 0f;
        _impacts[index].Source.Play();
    }

    // Swells quickly, then shrinks back to nothing: size = FlashSize * rise * ( 1 - t ).
    private void AnimateFlash()
    {
        if (_current < 0 || _flashAge > FlashTime)
        {
            return;
        }

        _flashAge += Time.DeltaTime;
        float t = Mathf.Clamp01(_flashAge / FlashTime);
        float rise = Mathf.Clamp01(t / SwellShare);
        float size = FlashSize * rise * (1f - t);
        _impacts[_current].Flash.Transform!.LocalScale = Vector3.One * (size * 0.5f / SphereRadius);
    }

    private void ShowDistance()
    {
        if (_hud is null || _camera is null || _current < 0)
        {
            return;
        }

        var (source, impact, _) = _impacts[_current];
        float distance = (impact.Transform!.Position - _camera.Transform!.Position).Magnitude;
        _hud.SetText("Range", $"Impact {_current + 1}: {distance:0} m from the camera    full within {source.InnerRadius:0} m, nothing past {source.OuterRadius:0} m");
    }
}
