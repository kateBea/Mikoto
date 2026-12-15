using Mikoto;

/// <summary>A keyboard settings panel: every GameSettings value, changed with a key
/// and shown on the canvas. The canvas's menu widgets make the same thing with buttons and
/// sliders ( the platformer demos' settings screens ).</summary>
[RequireComponent(typeof(Canvas))]
public sealed class SettingsPanel : Behaviour
{
    private static readonly int[] FrameCaps = [0, 30, 60, 120, 144];
    private static readonly Key[] PresetKeys = [Key.Alpha1, Key.Alpha2, Key.Alpha3, Key.Alpha4];
    private const float VolumeStep = 0.1f;

    private Canvas _canvas = null!;
    private int _resolution = -1;
    private string _status = "";

    private void Start() => _canvas = GetComponent<Canvas>()!;

    private void Update()
    {
        HandleKeys();

        _canvas.SetText("Window", $"[O] Window: {GameSettings.WindowMode}   [P] Size: {GameSettings.Width} x {GameSettings.Height}   [U] VSync: {OnOff(GameSettings.VSync)}   [I] Frame cap: {(GameSettings.FrameCap == 0 ? "none" : GameSettings.FrameCap)}");
        _canvas.SetText("Preset", $"[1-4] Preset: {GameSettings.QualityPreset}");
        _canvas.SetText("Quality", $"[Q] Shadows: {OnOff(GameSettings.Shadows)} {GameSettings.ShadowQuality}   [W] AO: {OnOff(GameSettings.AmbientOcclusion)}   [E] AA: {GameSettings.AntiAliasing}   [R] Render: {GameSettings.RenderResolution}");
        _canvas.SetText("Effects", $"[T] Bloom: {OnOff(GameSettings.Bloom)}   [Y] RT shadows: {(GameSettings.IsRayTracingSupported ? OnOff(GameSettings.RayTracedShadows) : "not supported")}");
        _canvas.SetText("Audio", $"[- / +] Master volume: {GameSettings.MasterVolume * 100.0f:0} %   [M] Music: {GameSettings.GetVolume("Music") * 100.0f:0} %");
        _canvas.SetText("Files", $"[S] Save   [L] Load   [Backspace] Defaults   {_status}");
    }

    private void HandleKeys()
    {
        for (int index = 0; index < 4; ++index)
        {
            if (Input.GetKeyDown(PresetKeys[index]))
            {
                GameSettings.QualityPreset = (QualityPreset)index;
            }
        }

        if (Input.GetKeyDown(Key.O))
        {
            GameSettings.WindowMode = (WindowMode)(((int)GameSettings.WindowMode + 1) % 3);
        }

        if (Input.GetKeyDown(Key.P))
        {
            _resolution = (_resolution + 1) % GameSettings.ResolutionCount;
            GameSettings.SetResolution(GameSettings.GetResolutionWidth(_resolution), GameSettings.GetResolutionHeight(_resolution));
        }

        if (Input.GetKeyDown(Key.U))
        {
            GameSettings.VSync = !GameSettings.VSync;
        }

        if (Input.GetKeyDown(Key.I))
        {
            int next = (Array.IndexOf(FrameCaps, GameSettings.FrameCap) + 1) % FrameCaps.Length;
            GameSettings.FrameCap = FrameCaps[next];
        }

        if (Input.GetKeyDown(Key.Q))
        {
            // Off, then on at each shadow quality.
            if (!GameSettings.Shadows)
            {
                GameSettings.Shadows = true;
                GameSettings.ShadowQuality = ShadowQuality.Low;
            }
            else if (GameSettings.ShadowQuality == ShadowQuality.High)
            {
                GameSettings.Shadows = false;
            }
            else
            {
                GameSettings.ShadowQuality = GameSettings.ShadowQuality + 1;
            }
        }

        if (Input.GetKeyDown(Key.W))
        {
            GameSettings.AmbientOcclusion = !GameSettings.AmbientOcclusion;
        }

        if (Input.GetKeyDown(Key.E))
        {
            GameSettings.AntiAliasing = (AntiAliasing)(((int)GameSettings.AntiAliasing + 1) % 4);
        }

        if (Input.GetKeyDown(Key.R))
        {
            GameSettings.RenderResolution = (RenderResolution)(((int)GameSettings.RenderResolution + 1) % 4);
        }

        if (Input.GetKeyDown(Key.T))
        {
            GameSettings.Bloom = !GameSettings.Bloom;
        }

        if (Input.GetKeyDown(Key.Y) && GameSettings.IsRayTracingSupported)
        {
            GameSettings.RayTracedShadows = !GameSettings.RayTracedShadows;
        }

        if (Input.GetKeyDown(Key.Minus) || Input.GetKeyDown(Key.KeypadMinus))
        {
            GameSettings.MasterVolume = Mathf.Clamp01(GameSettings.MasterVolume - VolumeStep);
        }

        if (Input.GetKeyDown(Key.Equals) || Input.GetKeyDown(Key.KeypadPlus))
        {
            GameSettings.MasterVolume = Mathf.Clamp01(GameSettings.MasterVolume + VolumeStep);
        }

        if (Input.GetKeyDown(Key.M))
        {
            float music = GameSettings.GetVolume("Music");
            GameSettings.SetVolume("Music", music <= 0.0f ? 1.0f : Mathf.Clamp01(music - 0.25f));
        }

        if (Input.GetKeyDown(Key.S))
        {
            _status = GameSettings.Save() ? "saved" : "could not save";
        }

        if (Input.GetKeyDown(Key.L))
        {
            GameSettings.Load();
            _status = "loaded";
        }

        if (Input.GetKeyDown(Key.Backspace))
        {
            GameSettings.ResetToDefaults();
            _status = "defaults ( not saved )";
        }
    }

    private static string OnOff(bool value) => value ? "on" : "off";
}
