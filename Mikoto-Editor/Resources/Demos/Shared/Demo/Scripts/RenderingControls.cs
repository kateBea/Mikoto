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
/// Adds the renderer's settings to the "Try it" card, those that are switched on here. Everything it changes ends with the game.
/// </summary>
public sealed class RenderingControls : Behaviour
{
    private const float LargestError = 8;
    private const int MostSamples = 8;

    [Tooltip("Raster or path tracing.")]
    public bool Renderer;

    [Tooltip("Virtual geometry and the levels of detail.")]
    public bool Geometry;

    [Tooltip("What smooths the edges.")]
    public bool AntiAliasing;

    [Tooltip("How the sun's shadows are made.")]
    public bool Shadows;

    [Tooltip("Where bounced light comes from.")]
    public bool BouncedLight;

    [Tooltip("Ray-traced reflections.")]
    public bool Reflections;

    [Tooltip("Paths for each pixel, and what cleans their noise.")]
    public bool PathTracer;

    [Tooltip("How finely light in fog is worked out.")]
    public bool Fog;

    [Tooltip("Pictures to choose from. The first one should be the picture itself.")]
    public RenderView[] Views = [];

    [Tooltip("The place among the card's controls; lower comes first.")]
    public int Order = 10;

    private void Awake() => Demo.AddControls(Build, Order);

    private void Build(DemoPanel panel)
    {
        bool traces = GameSettings.IsRayTracingSupported;

        if (Renderer && traces)
        {
            panel.Choice("Renderer", ["Raster", "Path tracing"], () => Rendering.PathTracing ? 1 : 0, choice => Rendering.PathTracing = choice == 1);
        }

        if (PathTracer && traces)
        {
            panel.Slider("Paths per pixel", 1, MostSamples, "", () => Rendering.PathSamples, samples => Rendering.PathSamples = (int)samples, 1);
            panel.Choice("Denoiser", () => Rendering.Denoiser, denoiser => Rendering.Denoiser = denoiser, null, Denoiser.Off, Denoiser.Nrd, Denoiser.Oidn, Denoiser.Dlss);
        }

        if (AntiAliasing)
        {
            panel.Choice("Anti-aliasing", ["Off", "MSAA 2x", "MSAA 4x", "MSAA 8x", "Temporal", "DLAA", "SMAA"], () => (int)GameSettings.AntiAliasing, choice => GameSettings.AntiAliasing = (AntiAliasing)choice);
            panel.Choice("Temporal quality", () => Rendering.TemporalQuality, quality => Rendering.TemporalQuality = quality);
            panel.Slider("Motion blur", 0, 360, "°", () => Rendering.MotionBlur, shutter => Rendering.MotionBlur = shutter, 15);
        }

        if (Geometry)
        {
            panel.Switch("Virtual geometry", () => Rendering.VirtualGeometry, on => Rendering.VirtualGeometry = on);
            panel.Slider("Level of detail", 0, LargestError, "px", () => Rendering.LevelOfDetailError, error => Rendering.LevelOfDetailError = error, 0.5f);
        }

        if (Shadows)
        {
            BuildShadows(panel, traces);
        }

        if (BouncedLight)
        {
            BuildBouncedLight(panel, traces);
        }

        if (Reflections && traces)
        {
            panel.Switch("Ray-traced reflections", () => Rendering.RayTracedReflections, on => Rendering.RayTracedReflections = on);
        }

        if (Fog)
        {
            panel.Choice("Fog quality", () => Rendering.FogQuality, quality => Rendering.FogQuality = quality);
        }

        if (Views.Length > 0)
        {
            panel.Choice("Shown", () => Rendering.View, view => Rendering.View = view, null, Views);
        }

        panel.Switch("GPU times", () => GameSettings.GpuOverlay != GpuOverlayDetail.Off, on => GameSettings.GpuOverlay = on ? GpuOverlayDetail.Groups : GpuOverlayDetail.Off);
    }

    private static void BuildShadows(DemoPanel panel, bool traces)
    {
        string[] kinds = traces ? ["Cascades", "Virtual shadow map", "Ray traced"] : ["Cascades", "Virtual shadow map"];

        panel.Choice("Sun's shadows", kinds, () => GameSettings.RayTracedShadows ? 2 : Rendering.VirtualShadowMaps ? 1 : 0, kind =>
        {
            GameSettings.RayTracedShadows = kind == 2;
            Rendering.VirtualShadowMaps = kind == 1;
        });
        panel.Choice("Shadow quality", () => GameSettings.ShadowQuality, quality => GameSettings.ShadowQuality = quality);
        panel.Switch("Contact shadows", () => Rendering.ContactShadows, on => Rendering.ContactShadows = on);
    }

    private static void BuildBouncedLight(DemoPanel panel, bool traces)
    {
        string[] sources = traces ? ["Sky", "Baked", "Ray traced"] : ["Sky", "Baked"];

        panel.Choice("Bounced light", sources, () => (int)Rendering.IndirectLight, source => Rendering.IndirectLight = (IndirectLight)source);

        if (traces)
        {
            panel.Choice("Its quality", () => GameSettings.IndirectLightQuality, quality => GameSettings.IndirectLightQuality = quality);
        }
    }
}
