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
/// Station 2, patterns. While the player stands on the pad its CameraShakeSource plays; stepping
/// off stops it, and the shake fades out over its blend out. The source reaches everywhere
/// ( OuterRadius 0 ), so how close the camera is doesn't matter here. Select a pad to edit its
/// layers in the Inspector, live in Play.
/// </summary>
[RequireComponent(typeof(CameraShakeSource))]
public sealed class ShakePad : Behaviour
{
    [Tooltip("The shake plays while the player is within this many metres of the pad's centre.")]
    public float Radius = 1.3f;

    [Tooltip("What the HUD calls this shake.")]
    public string Label = "";

    public string HudName = "Shake HUD";

    private CameraShakeSource _source = null!;
    private Actor? _player;
    private Canvas? _hud;
    private bool _playing;

    private void Start()
    {
        _source = GetComponent<CameraShakeSource>()!;
        _player = Actor.FindWithTag("Player");
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        if (_player is null)
        {
            return;
        }

        Vector3 offset = _player.Transform!.Position - Transform!.Position;
        offset.Y = 0f;
        bool inside = offset.Magnitude < Radius;

        if (inside && !_playing)
        {
            _source.Play();
            _hud?.SetText("Pad", $"{Label}: shaking until you step off");
        }
        else if (!inside && _playing)
        {
            _source.Stop();
            _hud?.SetText("Pad", "");
        }

        _playing = inside;
    }
}
