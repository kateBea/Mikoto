using Mikoto;

/// <summary>
/// "Turned to dust": turns the statue to dust and back. The dust is a burst born on the whole of the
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

    private ParticleSystem? _dust;
    private ParticleSystem? _flash;
    private AudioSource? _audio;
    private bool _gone;
    private float _since;

    private void Awake() => Demo.AddControls(panel => panel.Switch("Statue is dust", () => _gone, Turn, Key.G), 2);

    private void Start()
    {
        _dust = Dust?.GetComponent<ParticleSystem>();
        _flash = Flash?.GetComponent<ParticleSystem>();
        _audio = GetComponent<AudioSource>();

        // Both bursts would fire as Play starts.
        _dust?.Stop();
        _flash?.Stop();
        _since = RestSeconds;
    }

    private void Update()
    {
        _since += Time.DeltaTime;

        if (_gone && Statue is { ActiveSelf: true } && _since >= HideDelay)
        {
            Statue.SetActive(false);
        }
    }

    private void Turn(bool gone)
    {
        if (_since < RestSeconds)
        {
            return;
        }

        _gone = gone;
        _since = 0f;

        if (!_gone)
        {
            Statue?.SetActive(true);
        }

        (_gone ? _dust : _flash)?.Restart();
        _audio?.PlayClip($"Assets/Audio/{(_gone ? "Dust" : "Reform")}.wav");
    }
}
