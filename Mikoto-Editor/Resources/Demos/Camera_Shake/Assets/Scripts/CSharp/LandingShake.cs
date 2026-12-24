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
/// Station 3, from scripts. Shakes the camera when the player lands from a fall, harder the
/// farther it fell. The height is tracked while airborne; on touching down the drop picks the
/// intensity for CameraShake.Play, which plays the default jolt with no source, so it reaches
/// the camera wherever it is.
/// </summary>
[RequireComponent(typeof(CharacterController))]
public sealed class LandingShake : Behaviour
{
    [Tooltip("Drops shorter than this, in metres, don't shake: an ordinary jump peaks near 1 m.")]
    public float MinDrop = 1.3f;

    [Tooltip("Drops this long or longer shake at MaxIntensity, in metres.")]
    public float FullDrop = 4f;

    public float MinIntensity = 0.3f;
    public float MaxIntensity = 1.8f;

    [Tooltip("Seconds a landing shake lasts.")]
    public float Duration = 0.45f;

    public string HudName = "Shake HUD";

    private CharacterController _controller = null!;
    private Canvas? _hud;
    private bool _wasGrounded = true;
    private float _peak;

    private void Start()
    {
        _controller = GetComponent<CharacterController>()!;
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        float height = Transform!.Position.Y;
        bool grounded = _controller.IsGrounded;

        if (!grounded)
        {
            _peak = _wasGrounded ? height : Mathf.Max(_peak, height);
        }
        else if (!_wasGrounded)
        {
            Land(_peak - height);
        }

        _wasGrounded = grounded;
    }

    private void Land(float drop)
    {
        if (drop < MinDrop)
        {
            return;
        }

        float intensity = Mathf.Lerp(MinIntensity, MaxIntensity, Mathf.InverseLerp(MinDrop, FullDrop, drop));
        CameraShake.Play(intensity, Duration);
        _hud?.SetText("Script", $"Landed from {drop:0.0} m: CameraShake.Play( {intensity:0.00}, {Duration:0.00} )");
    }
}
