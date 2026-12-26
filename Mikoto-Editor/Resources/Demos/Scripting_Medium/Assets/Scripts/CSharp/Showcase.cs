using Mikoto;

/// <summary>Station 5: the engine components from a script. The lamp flickers ( Light ); the key
/// makes the dancer change dance ( Animator.CrossFade ), puffs the particles
/// ( ParticleSystem.Restart ), plays the chime ( AudioSource.PlayClip ) and counts on a canvas
/// ( Canvas.SetText ).</summary>
public sealed class Showcase : Behaviour
{
    public Key PlayKey = Key.J;

    [Header("Scene")]
    public string LampName = "Lamp / C#";
    public string DancerName = "Dancer / C#";
    public string EmitterName = "Puff / C#";
    public string HudName = "Station HUD";
    public string HudElement = "C# count";
    public AudioClip? Chime;

    // The dances the key steps through, as the dancer's model names its clips.
    private static readonly string[] Dances = ["Idle", "Walking", "Running", "Jump"];

    private Light? _lamp;
    private Animator? _dancer;
    private ParticleSystem? _puff;
    private AudioSource? _audio;
    private Canvas? _hud;
    private float _baseIntensity;
    private int _presses;

    private void Start()
    {
        _lamp = Actor.Find(LampName)?.GetComponent<Light>();
        _dancer = Actor.Find(DancerName)?.GetComponent<Animator>();
        _puff = Actor.Find(EmitterName)?.GetComponent<ParticleSystem>();
        _audio = GetComponent<AudioSource>();
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _baseIntensity = _lamp?.Intensity ?? 0.0f;
    }

    private void Update()
    {
        // Two sines at unrelated rates make an uneven flicker.
        float time = (float)Time.Elapsed;

        if (_lamp is not null)
        {
            _lamp.Intensity = _baseIntensity * (0.8f + 0.12f * MathF.Sin(time * 7.3f) + 0.08f * MathF.Sin(time * 17.9f));
        }

        if (!Input.GetKeyDown(PlayKey))
        {
            return;
        }

        ++_presses;
        _dancer?.CrossFade(Dances[_presses % Dances.Length], 0.3f);
        _puff?.Restart();

        if (_audio is not null && Chime is not null)
        {
            _audio.PlayClip(Chime);
        }

        _hud?.SetText(HudElement, $"C#: {_presses}");
    }
}
