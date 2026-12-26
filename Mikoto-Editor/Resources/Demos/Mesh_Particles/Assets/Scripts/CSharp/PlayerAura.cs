using Mikoto;

/// <summary>
/// Q raises or drops an aura on the player. The effect is born on the player's animated mesh ( its
/// Mesh source ), and only its Rate parameter changes, so particles already alive finish on their own.
/// </summary>
[RequireComponent(typeof(ParticleSystem))]
public sealed class PlayerAura : Behaviour
{
    [Tooltip("Particles per second at full strength.")]
    public float FullRate = 2200f;

    [Tooltip("Seconds the aura takes to rise or fade.")]
    public float FadeSeconds = 0.5f;

    private ParticleSystem _particles = null!;
    private AudioSource? _audio;
    private bool _on;
    private float _strength;

    private void Awake() => Demo.AddControls(panel => panel.Switch("Aura", () => _on, Turn, Key.Q), 1);

    private void Start()
    {
        _particles = GetComponent<ParticleSystem>()!;
        _audio = GetComponent<AudioSource>();
    }

    private void Turn(bool on)
    {
        _on = on;
        _audio?.PlayClip("Assets/Audio/Aura.wav");
    }

    private void Update()
    {
        float goal = _on ? 1f : 0f;

        if (_strength != goal)
        {
            float step = Time.DeltaTime / FadeSeconds;
            _strength = _on ? Mathf.Min(goal, _strength + step) : Mathf.Max(goal, _strength - step);
            _particles.SetFloat("Rate", FullRate * _strength);
        }
    }
}
