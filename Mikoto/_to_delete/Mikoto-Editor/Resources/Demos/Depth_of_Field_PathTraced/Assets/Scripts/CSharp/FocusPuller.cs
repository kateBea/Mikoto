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
/// The demo's camera operator. Keys 1 to 5 cut to a shot: the camera takes the pose of the actor
/// "Shot N / camera" and focuses on "Shot N / near". F racks focus between the shot's near and far
/// subjects; the arrows set focus and f-stop by hand, B changes the aperture's blades and G turns
/// depth of field off and on.
/// </summary>
/// <remarks>Nothing changes while no key is used, so the path tracer keeps adding samples.</remarks>
[RequireComponent(typeof(Camera))]
public sealed class FocusPuller : Behaviour
{
    /// <summary>A shot's title and lens. The lens is linked to the field of view, so a longer one frames tighter.</summary>
    private readonly record struct Shot(string Title, float FocalLength, float FStop);

    private static readonly Shot[] Shots =
    [
        new("1  Focus rail", 50f, 1.8f),
        new("2  Bokeh", 85f, 1.4f),
        new("3  Through a fence", 50f, 1.8f),
        new("4  Slightly out of focus", 50f, 4f),
        new("5  Hair and glass", 85f, 2f),
    ];

    private static readonly Key[] ShotKeys = [Key.Alpha1, Key.Alpha2, Key.Alpha3, Key.Alpha4, Key.Alpha5];

    /// <summary>What B steps through: a blade count and how round the blades leave the opening.</summary>
    private static readonly (string Name, int Count, float Curvature)[] Diaphragms =
        [("5 straight blades", 5, 0f), ("6 straight blades", 6, 0f), ("7 curved blades", 7, 0.5f), ("round", 9, 1f)];

    private const float NearestFocus = 0.4f;
    private const float FarthestFocus = 100f;
    private const float WidestFStop = 1.4f;
    private const float NarrowestFStop = 22f;

    [Tooltip("Seconds F takes to move focus between the two subjects.")]
    public float RackSeconds = 1.5f;

    [Tooltip("How fast the up and down arrows move focus: 1 multiplies the distance by e in a second.")]
    public float FocusSpeed = 0.5f;

    [Tooltip("Stops a second the left and right arrows change the aperture by.")]
    public float StopSpeed = 1.5f;

    public string HudName = "Depth of field HUD";

    private Camera _camera = null!;
    private Canvas? _hud;
    private int _shot;
    private int _diaphragm;
    private bool _far;
    private float _from;
    private float _to;
    private float _rack = 1f;

    private void Start()
    {
        _camera = GetComponent<Camera>()!;
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _camera.DepthOfField = true;
        Fit(0);
        Cut(0);
    }

    private void Update()
    {
        for (int index = 0; index < Shots.Length; index++)
        {
            if (Input.GetKeyDown(ShotKeys[index]))
            {
                Cut(index);
            }
        }

        if (Input.GetKeyDown(Key.G))
        {
            _camera.DepthOfField = !_camera.DepthOfField;
            ShowState();
        }

        if (Input.GetKeyDown(Key.B))
        {
            Fit((_diaphragm + 1) % Diaphragms.Length);
            ShowState();
        }

        if (Input.GetKeyDown(Key.F))
        {
            _far = !_far;
            _from = _camera.FocusDistance;
            _to = DistanceTo(_far ? "far" : "near");
            _rack = 0f;
        }

        Rack();
        AdjustByHand();
    }

    private void Cut(int index)
    {
        _shot = index;
        _far = false;
        _rack = 1f;

        if (Actor.Find($"Shot {index + 1} / camera") is { } pose)
        {
            Transform.Position = pose.Transform.Position;
            Transform.Rotation = pose.Transform.Rotation;
        }

        _camera.FocalLength = Shots[index].FocalLength;
        _camera.Aperture = Shots[index].FStop;
        _camera.FocusDistance = DistanceTo("near");
        ShowState();
    }

    private void Fit(int index)
    {
        _diaphragm = index;
        _camera.BladeCount = Diaphragms[index].Count;
        _camera.BladeCurvature = Diaphragms[index].Curvature;
    }

    /// <summary>
    /// Moves focus as a lens's ring does, evenly in 1 / distance: blur grows with the difference of the
    /// two distances' inverses, so this looks even where a straight move in metres would jump up close.
    /// </summary>
    private void Rack()
    {
        if (_rack >= 1f)
        {
            return;
        }

        _rack = Mathf.Clamp01(_rack + Time.DeltaTime / RackSeconds);
        float ease = _rack * _rack * (3f - 2f * _rack);
        _camera.FocusDistance = 1f / (1f / _from + (1f / _to - 1f / _from) * ease);
        ShowState();
    }

    private void AdjustByHand()
    {
        float focus = Held(Key.UpArrow) - Held(Key.DownArrow);
        float stops = Held(Key.RightArrow) - Held(Key.LeftArrow);

        if (focus == 0f && stops == 0f)
        {
            return;
        }

        _rack = 1f;
        _camera.FocusDistance = Mathf.Clamp(_camera.FocusDistance * MathF.Exp(focus * FocusSpeed * Time.DeltaTime), NearestFocus, FarthestFocus);

        // A stop halves the light: the f-number grows by the square root of two.
        _camera.Aperture = Mathf.Clamp(_camera.Aperture * MathF.Pow(2f, 0.5f * stops * StopSpeed * Time.DeltaTime), WidestFStop, NarrowestFStop);
        ShowState();
    }

    private static float Held(Key key) => Input.GetKey(key) ? 1f : 0f;

    /// <summary>The focus distance that makes a subject sharp: along the view, not straight to it.</summary>
    private float DistanceTo(string subject)
    {
        // A camera looks down its actor's -Z axis.
        Vector3 view = Transform.Forward * -1f;
        Vector3 offset = (Actor.Find($"Shot {_shot + 1} / {subject}")?.Transform.Position ?? Transform.Position + view * 3f) - Transform.Position;
        return Mathf.Clamp(Vector3.Dot(offset, view), NearestFocus, FarthestFocus);
    }

    private void ShowState()
    {
        _hud?.SetText("Shot", Shots[_shot].Title);
        _hud?.SetText("Lens", _camera.DepthOfField
            ? $"{_camera.FocalLength:0} mm    f/{_camera.Aperture:0.0}    focus {_camera.FocusDistance:0.00} m    {Diaphragms[_diaphragm].Name}"
            : "Depth of field off");
    }
}
