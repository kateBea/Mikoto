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
/// Station 4, AddComponent. Near the console, E copies the crate on the shelf ( it has a collider
/// and no rigid body, so it stays put ) above the drop point and gives the copy a Rigidbody, so
/// it falls. T gives the newest crate a Light, or takes it away. R removes every crate's
/// Rigidbody: they freeze where they are and stay solid. The copies carry the Crate tag, which
/// is how R finds them.
/// </summary>
public sealed class ComponentWorkshop : Behaviour
{
    private const string CrateTag = "Crate";
    private const float DropDotRadius = 0.15f;

    [Header("Controls")]
    public Key DropKey = Key.E;
    public Key LampKey = Key.T;
    public Key FreezeKey = Key.R;

    [Tooltip("The keys work while the player is this close to the console, in metres.")]
    public float Reach = 7f;

    [Header("Crates")]
    public string TemplateName = "Crate template";
    public string DropPointName = "Drop point";

    [Tooltip("The oldest crate goes when there would be more than this.")]
    public int MaxCrates = 12;

    [Tooltip("Kilograms each crate weighs once it has a Rigidbody.")]
    public float CrateMass = 20f;

    [Tooltip("How far, in metres, a crate may land from the drop point, so they tumble.")]
    public float Scatter = 0.4f;

    [Header("Lamp")]
    public Color LampColor = new(1f, 0.7f, 0.35f);

    [Tooltip("Lumens.")]
    public float LampIntensity = 200000f;

    [Tooltip("Metres.")]
    public float LampRange = 5f;

    [Header("Scene")]
    public string HudName = "Toolkit HUD";

    private static readonly Color DropColor = new(0.3f, 0.85f, 1f);

    private readonly List<Actor> _crates = [];
    private readonly Random _random = new(46);
    private Actor? _player;
    private Actor? _template;
    private Actor? _dropPoint;
    private Canvas? _hud;

    private void Start()
    {
        _player = Actor.FindWithTag("Player");
        _template = Actor.Find(TemplateName);
        _dropPoint = Actor.Find(DropPointName);
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        if (_template is null || _dropPoint is null)
        {
            return;
        }

        Vector3 drop = _dropPoint.Transform!.Position;
        Debug.DrawSphere(drop, DropDotRadius, DropColor);

        bool near = _player is not null && (_player.Transform!.Position - Transform.Position).Magnitude <= Reach;

        if (near && Input.GetKeyDown(DropKey))
        {
            Drop(drop);
        }

        if (near && Input.GetKeyDown(LampKey) && _crates.Count > 0)
        {
            ToggleLamp(_crates[^1]);
        }

        if (near && Input.GetKeyDown(FreezeKey))
        {
            foreach (var crate in Actor.FindActorsWithTag(CrateTag))
            {
                crate.RemoveComponent<Rigidbody>();
            }
        }

        int moving = 0;

        foreach (var crate in _crates)
        {
            moving += crate.GetComponent<Rigidbody>() is null ? 0 : 1;
        }

        string keys = near ? "E: drop a crate    T: lamp on the newest    R: freeze them all" : "walk up to the console";
        _hud?.SetText("Workshop", $"4  AddComponent: {_crates.Count} crates, {moving} with a Rigidbody    {keys}");
    }

    private void Drop(Vector3 drop)
    {
        var offset = new Vector3(((float)_random.NextDouble() - 0.5f) * 2f * Scatter, 0f, ((float)_random.NextDouble() - 0.5f) * 2f * Scatter);
        var crate = Actor.Instantiate(_template!, drop + offset, Quaternion.Euler(0f, (float)_random.NextDouble() * 90f, 0f));

        if (crate is null)
        {
            return;
        }

        crate.Name = $"Crate {_crates.Count + 1}";
        crate.Tag = CrateTag;

        // A new Rigidbody starts kinematic, as the Add Component menu's does; falling needs dynamic.
        if (crate.AddComponent<Rigidbody>() is { } body)
        {
            body.IsKinematic = false;
            body.UseGravity = true;
            body.Mass = CrateMass;
        }

        _crates.Add(crate);

        if (_crates.Count > MaxCrates)
        {
            Actor.Destroy(_crates[0]);
            _crates.RemoveAt(0);
        }
    }

    private void ToggleLamp(Actor crate)
    {
        if (crate.GetComponent<Light>() is not null)
        {
            crate.RemoveComponent<Light>();
            return;
        }

        if (crate.AddComponent<Light>() is { } lamp)
        {
            lamp.Color = LampColor;
            lamp.Intensity = LampIntensity;
            lamp.Range = LampRange;
        }
    }
}
