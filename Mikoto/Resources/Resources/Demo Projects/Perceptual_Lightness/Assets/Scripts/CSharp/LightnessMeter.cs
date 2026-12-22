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
/// The demo's camera operator. Keys 1 to 3 cut to a view: the camera takes the pose of the actor
/// "View N / camera". L changes what auto exposure meters, luminance or perceived lightness.
/// </summary>
/// <remarks>
/// The camera itself meters luminance. A post-process volume that covers the whole scene overrides its
/// exposure settings with the same ones but for Perceived lightness, so L only turns the volume on and off.
/// </remarks>
public sealed class LightnessMeter : Behaviour
{
    private const string HudName = "Perceptual lightness HUD";
    private const string VolumeName = "Perceived lightness metering";

    private static readonly string[] Views = ["1  Equal luminance", "2  Neon room", "3  The same room, white light"];
    private static readonly Key[] ViewKeys = [Key.Alpha1, Key.Alpha2, Key.Alpha3];

    private Canvas? _hud;
    private Actor? _volume;
    private int _view;
    private bool _perceived;

    private void Start()
    {
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _volume = Actor.Find(VolumeName);
        Meter(false);
        Cut(0);
    }

    private void Update()
    {
        for (int index = 0; index < Views.Length; index++)
        {
            if (Input.GetKeyDown(ViewKeys[index]))
            {
                Cut(index);
            }
        }

        if (Input.GetKeyDown(Key.L))
        {
            Meter(!_perceived);
        }
    }

    private void Cut(int index)
    {
        _view = index;

        if (Actor.Find($"View {index + 1} / camera") is { Transform: { } pose })
        {
            Transform.Position = pose.Position;
            Transform.Rotation = pose.Rotation;
        }

        ShowState();
    }

    private void Meter(bool perceived)
    {
        _perceived = perceived;
        _volume?.SetActive(perceived);
        ShowState();
    }

    private void ShowState()
    {
        _hud?.SetText("View", Views[_view]);
        _hud?.SetText("Metering", _perceived ? "Auto exposure meters perceived lightness" : "Auto exposure meters luminance");
    }
}
