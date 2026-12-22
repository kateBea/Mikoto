using Mikoto;

/// <summary>
/// Station 4. Keys 1 to 4 turn one particle effect into fire, ice, poison or arcane light by
/// setting its user parameters: how many particles are born, their size and colour, and which way
/// they are pulled. The values blend over a moment, since a parameter can change every frame.
/// </summary>
[RequireComponent(typeof(ParticleSystem))]
public sealed class ElementSwitch : Behaviour
{
    private readonly record struct Element(Key Key, string Name, string Sound, float Rate, float Size, Color Tint, Vector3 Rise);

    private static readonly Element[] Elements =
    [
        new(Key.Alpha1, "Fire", "Ignite", 3000f, 0.32f, new Color(1.7f, 0.5f, 0.08f, 0.6f), new Vector3(0f, 3.4f, 0f)),
        new(Key.Alpha2, "Ice", "Ice", 1200f, 0.08f, new Color(0.6f, 1.2f, 1.9f, 0.9f), new Vector3(0f, -0.6f, 0f)),
        new(Key.Alpha3, "Poison", "Bubbles", 600f, 0.2f, new Color(0.35f, 1.5f, 0.15f, 0.7f), new Vector3(0f, 0.9f, 0f)),
        new(Key.Alpha4, "Arcane", "Arcane", 1800f, 0.11f, new Color(1.3f, 0.35f, 2.2f, 0.9f), new Vector3(1.4f, 1.6f, 0f)),
    ];

    [Tooltip("Seconds one element takes to become the next.")]
    public float BlendSeconds = 0.6f;

    public string HudName = "Demo HUD";

    private ParticleSystem _particles = null!;
    private AudioSource? _audio;
    private Canvas? _hud;
    private Element _from;
    private Element _to;
    private float _blend = 1f;

    private void Start()
    {
        _particles = GetComponent<ParticleSystem>()!;
        _audio = GetComponent<AudioSource>();
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _from = _to = Elements[0];
        Apply(1f);
        ShowName();
    }

    private void Update()
    {
        foreach (Element element in Elements)
        {
            if (Input.GetKeyDown(element.Key) && element != _to)
            {
                Begin(element);
            }
        }

        if (_blend < 1f)
        {
            _blend = Mathf.Clamp01(_blend + Time.DeltaTime / BlendSeconds);
            Apply(_blend);
        }
    }

    private void Begin(Element next)
    {
        // From the values in use, also halfway through another change.
        _from = new Element(_to.Key, _to.Name, _to.Sound, _particles.GetFloat("Rate"), _particles.GetFloat("Size"), _particles.GetColor("Tint"), _particles.GetVector("Rise"));
        _to = next;
        _blend = 0f;
        _audio?.PlayClip($"Assets/Audio/{next.Sound}.wav");
        ShowName();
    }

    private void Apply(float t)
    {
        _particles.SetFloat("Rate", _from.Rate + (_to.Rate - _from.Rate) * t);
        _particles.SetFloat("Size", _from.Size + (_to.Size - _from.Size) * t);
        _particles.SetColor("Tint", Color.Lerp(_from.Tint, _to.Tint, t));
        _particles.SetVector("Rise", _from.Rise + (_to.Rise - _from.Rise) * t);
    }

    private void ShowName() => _hud?.SetText("Element", $"Element: {_to.Name}");
}
