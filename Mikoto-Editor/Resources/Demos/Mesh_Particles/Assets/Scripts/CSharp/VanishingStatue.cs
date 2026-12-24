using Mikoto;

/// <summary>
/// Station 5. G turns the statue to dust and back. The dust is a burst born on the whole of the
/// statue's surface, so it holds the statue's shape for a moment; the statue hides just after, once
/// the grains cover it. The way back is a burst of sparks on the same surface.
/// </summary>
public sealed class VanishingStatue : Behaviour
{
    public Actor? Statue;
    public Actor? Dust;
    public Actor? Flash;

    [Tooltip("Seconds the statue stays under its dust before it hides.")]
    public float HideDelay = 0.08f;

    [Tooltip("Seconds until the statue can come back.")]
    public float RestSeconds = 1.5f;

    public string HudName = "Demo HUD";

    private ParticleSystem? _dust;
    private ParticleSystem? _flash;
    private AudioSource? _audio;
    private Canvas? _hud;
    private bool _gone;
    private float _since;

    private void Start()
    {
        _dust = Dust?.GetComponent<ParticleSystem>();
        _flash = Flash?.GetComponent<ParticleSystem>();
        _audio = GetComponent<AudioSource>();
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();

        // Both bursts would fire as Play starts.
        _dust?.Stop();
        _flash?.Stop();
        _since = RestSeconds;
        ShowState();
    }

    private void Update()
    {
        _since += Time.DeltaTime;

        if (_gone && Statue is { ActiveSelf: true } && _since >= HideDelay)
        {
            Statue.SetActive(false);
        }

        if (Input.GetKeyDown(Key.G) && _since >= RestSeconds)
        {
            _gone = !_gone;
            _since = 0f;

            if (!_gone)
            {
                Statue?.SetActive(true);
            }

            (_gone ? _dust : _flash)?.Restart();
            _audio?.PlayClip($"Assets/Audio/{(_gone ? "Dust" : "Reform")}.wav");
            ShowState();
        }
    }

    private void ShowState() => _hud?.SetText("Statue", _gone ? "Statue: dust ( G brings it back )" : "Statue: whole ( G )");
}
