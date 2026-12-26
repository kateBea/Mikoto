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
/// The demo's camera operator. It cuts to a shot: the camera takes the pose of the actor "Shot N / camera" and focuses on
/// "Shot N / near". It racks focus between the shot's near and far subjects, and sets focus, f-stop, the aperture's blades and
/// the renderer by hand.
/// </summary>
/// <remarks>Nothing changes while nothing is touched, so the path tracer keeps adding samples.</remarks>
[RequireComponent(typeof(Camera))]
public sealed class FocusPuller : Behaviour, IDemoVisitor
{
    /// <summary>A shot's title and lens. The lens is linked to the field of view, so a longer one frames tighter.</summary>
    private readonly record struct Shot(string Title, float FocalLength, float FStop);

    private static readonly Shot[] Shots =
    [
        new("Focus rail", 50f, 1.8f),
        new("Bokeh", 85f, 1.4f),
        new("Through a fence", 50f, 1.8f),
        new("Slightly out of focus", 50f, 4f),
        new("Hair and glass", 85f, 2f),
    ];

    /// <summary>The choices of an aperture: a blade count and how round the blades leave the opening.</summary>
    private static readonly (string Name, int Count, float Curvature)[] Diaphragms =
        [("5 blades", 5, 0f), ("6 blades", 6, 0f), ("7 curved", 7, 0.5f), ("Round", 9, 1f)];

    private const float NearestFocus = 0.4f;
    private const float FarthestFocus = 30f;
    private const float WidestFStop = 1.4f;
    private const float NarrowestFStop = 22f;

    [Tooltip("Seconds a rack takes to move focus between the two subjects.")]
    public float RackSeconds = 1.5f;

    private Camera _camera = null!;
    private int _shot;
    private int _diaphragm;
    private bool _far;
    private float _from;
    private float _to;
    private float _rack = 1f;

    public Vector3 Position => Transform.Position;

    public IReadOnlyList<DemoKey> Keys { get; } = [];

    /// <summary>Cuts to the shot that was taken from there.</summary>
    public void Visit(Vector3 position, Vector3 target) =>
        Cut(Enumerable.Range(0, Shots.Length).MinBy(index => ((Actor.Find($"Shot {index + 1} / camera")?.Transform.Position ?? Vector3.Zero) - position).Magnitude));

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Choice("Shot", Array.ConvertAll(Shots, shot => shot.Title), () => _shot, Cut, Key.Alpha1);
        panel.Choice("Renderer", ["Raster", "Path tracing"], () => Rendering.PathTracing ? 1 : 0, choice => Rendering.PathTracing = choice == 1);
        panel.Switch("Depth of field", () => _camera.DepthOfField, on => _camera.DepthOfField = on, Key.G);
        panel.Button("Rack focus", BeginRack, Key.F);
        panel.Slider("Focus", NearestFocus, FarthestFocus, "m", () => _camera.FocusDistance, Focus, 0.05f);
        panel.Slider("f-stop", WidestFStop, NarrowestFStop, "", () => _camera.Aperture, stop => _camera.Aperture = stop, 0.1f);
        panel.Choice("Blades", Array.ConvertAll(Diaphragms, blades => blades.Name), () => _diaphragm, Fit);
        panel.Readout("Lens", () => $"{_camera.FocalLength:0} mm");
    });

    private void Start()
    {
        _camera = GetComponent<Camera>()!;
        _camera.DepthOfField = true;
        Fit(0);
        Cut(0);
        DemoVisitor.Current = this;
    }

    private void OnDestroy() => DemoVisitor.Leave(this);

    private void Update() => Rack();

    private void BeginRack()
    {
        _far = !_far;
        _from = _camera.FocusDistance;
        _to = DistanceTo(_far ? "far" : "near");
        _rack = 0f;
    }

    private void Focus(float distance)
    {
        _rack = 1f;
        _camera.FocusDistance = distance;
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
    }

    /// <summary>The focus distance that makes a subject sharp: along the view, not straight to it.</summary>
    private float DistanceTo(string subject)
    {
        // A camera looks down its actor's -Z axis.
        Vector3 view = Transform.Forward * -1f;
        Vector3 offset = (Actor.Find($"Shot {_shot + 1} / {subject}")?.Transform.Position ?? Transform.Position + view * 3f) - Transform.Position;
        return Mathf.Clamp(Vector3.Dot(offset, view), NearestFocus, FarthestFocus);
    }
}
