using Mikoto;

/// <summary>The settings controls of a menu canvas ( the same element names in both games ):
/// window mode, resolution, quality, frame cap, VSync, bloom, ray-traced shadows where the GPU
/// has them, and the master volume. Changes apply at once; leaving saves them.</summary>
public sealed class SettingsScreen
{
    private static readonly int[] FrameCaps = [0, 30, 60, 120, 144];
    private static readonly string[] Controls = ["Window mode", "Resolution", "Quality", "Frame cap", "VSync", "Bloom", "RT shadows", "Volume"];

    private readonly Canvas _ui;

    public SettingsScreen(Canvas ui) => _ui = ui;

    /// <summary>Puts the saved values into the controls.</summary>
    public void Fill()
    {
        var resolutions = new List<string>();

        for (int index = 0; index < GameSettings.ResolutionCount; ++index)
        {
            resolutions.Add($"{GameSettings.GetResolutionWidth(index)} x {GameSettings.GetResolutionHeight(index)}");
        }

        if (resolutions.Count > 0)
        {
            _ui.SetOptions("Resolution", string.Join("\n", resolutions));
        }

        _ui.SetSelected("Resolution", Math.Max(0, resolutions.IndexOf($"{GameSettings.Width} x {GameSettings.Height}")));
        _ui.SetSelected("Window mode", (int)GameSettings.WindowMode);
        _ui.SetSelected("Quality", Math.Min((int)GameSettings.QualityPreset, _ui.GetOptionCount("Quality") - 1));
        _ui.SetSelected("Frame cap", Math.Max(0, Array.IndexOf(FrameCaps, GameSettings.FrameCap)));
        _ui.SetValue("VSync", GameSettings.VSync ? 1.0f : 0.0f);
        _ui.SetValue("Bloom", GameSettings.Bloom ? 1.0f : 0.0f);
        _ui.SetValue("Volume", GameSettings.MasterVolume);

        bool rayTracing = _ui.HasElement("RT shadows") && GameSettings.IsRayTracingSupported;

        if (_ui.HasElement("RT shadows"))
        {
            _ui.SetValue("RT shadows", rayTracing && GameSettings.RayTracedShadows ? 1.0f : 0.0f);
            _ui.SetInteractable("RT shadows", rayTracing);
        }

        // Filling the controls is not the player changing them.
        foreach (string control in Controls)
        {
            if (_ui.HasElement(control))
            {
                _ = _ui.WasValueChanged(control);
            }
        }

        UpdateLabels();
    }

    /// <summary>Applies this frame's changes.</summary>
    public void Update()
    {
        if (_ui.WasValueChanged("Window mode"))
        {
            GameSettings.WindowMode = (WindowMode)_ui.GetSelected("Window mode");
        }

        if (_ui.WasValueChanged("Resolution") && GameSettings.ResolutionCount > 0)
        {
            int index = _ui.GetSelected("Resolution");
            GameSettings.SetResolution(GameSettings.GetResolutionWidth(index), GameSettings.GetResolutionHeight(index));
        }

        if (_ui.WasValueChanged("Quality"))
        {
            GameSettings.QualityPreset = (QualityPreset)_ui.GetSelected("Quality");
        }

        if (_ui.WasValueChanged("Frame cap"))
        {
            GameSettings.FrameCap = FrameCaps[_ui.GetSelected("Frame cap")];
        }

        if (_ui.WasValueChanged("VSync"))
        {
            GameSettings.VSync = _ui.GetValue("VSync") > 0.5f;
        }

        if (_ui.WasValueChanged("Bloom"))
        {
            GameSettings.Bloom = _ui.GetValue("Bloom") > 0.5f;
        }

        if (_ui.HasElement("RT shadows") && _ui.WasValueChanged("RT shadows") && GameSettings.IsRayTracingSupported)
        {
            GameSettings.RayTracedShadows = _ui.GetValue("RT shadows") > 0.5f;
        }

        if (_ui.WasValueChanged("Volume"))
        {
            GameSettings.MasterVolume = _ui.GetValue("Volume");
        }

        UpdateLabels();
    }

    public void Save() => GameSettings.Save();

    private void UpdateLabels()
    {
        _ui.SetText("Volume label", $"Master volume  {GameSettings.MasterVolume * 100.0f:0} %");
        _ui.SetText("VSync", GameSettings.VSync ? "On" : "Off");
        _ui.SetText("Bloom", GameSettings.Bloom ? "On" : "Off");

        if (_ui.HasElement("RT shadows"))
        {
            _ui.SetText("RT shadows", !GameSettings.IsRayTracingSupported ? "Not supported" : GameSettings.RayTracedShadows ? "On" : "Off");
        }
    }
}
