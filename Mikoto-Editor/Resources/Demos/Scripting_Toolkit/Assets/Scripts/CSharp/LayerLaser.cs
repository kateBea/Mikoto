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
/// Station 3, layers. The laser fires down the lane through a ghost block ( layer Ignore
/// Raycast ), a glass pane ( layer Glass ) and a target ( layer Targets ) to the wall behind
/// ( Default ). L cycles the ray's layer mask, and the beam stops at the first body on a layer
/// the mask includes. Project Settings › Tags and layers names the layers.
/// </summary>
public sealed class LayerLaser : Behaviour
{
    private const float HitDotRadius = 0.12f;

    public Key CycleKey = Key.L;

    [Tooltip("How far the laser reaches, in metres.")]
    public float Range = 30f;

    [Header("Scene")]
    public string HudName = "Toolkit HUD";

    private static readonly Color BeamColor = new(1f, 0.2f, 0.25f);
    private static readonly Color HitColor = new(1f, 0.9f, 0.3f);

    // What each mode is called, and its mask, built from the layers' names in Start.
    private readonly List<(string Name, int Mask)> _modes = [];
    private int _mode;
    private Canvas? _hud;

    private void Start()
    {
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _modes.Add(("default ( all but Ignore Raycast )", LayerMask.DefaultRaycastLayers));
        _modes.Add(("Targets only", LayerMask.GetMask("Targets")));
        _modes.Add(("Default only", LayerMask.GetMask("Default")));
        _modes.Add(("Glass and Targets", LayerMask.GetMask("Glass, Targets")));
        _modes.Add(("Everything", LayerMask.Everything));
    }

    private void Update()
    {
        if (Input.GetKeyDown(CycleKey))
        {
            _mode = (_mode + 1) % _modes.Count;
        }

        var (name, mask) = _modes[_mode];
        Vector3 origin = Transform.Position;
        Vector3 direction = -Transform.Forward;
        string result = "nothing";

        if (Physics.Raycast(origin, direction, out var hit, Range, mask))
        {
            Debug.DrawLine(origin, hit.Point, BeamColor);
            Debug.DrawSphere(hit.Point, HitDotRadius, HitColor);

            if (hit.Actor is { } actor)
            {
                result = $"{actor.Name} ( layer {actor.Layer}: {LayerMask.LayerToName(actor.Layer)} )";
            }
        }
        else
        {
            Debug.DrawRay(origin, direction * Range, BeamColor);
        }

        _hud?.SetText("Layers", $"3  Layers, mask {name}: hits {result}    L: next mask");
    }
}
