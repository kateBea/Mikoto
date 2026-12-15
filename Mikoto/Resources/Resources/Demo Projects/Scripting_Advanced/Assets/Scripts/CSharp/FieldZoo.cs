using Mikoto;

/// <summary>A mood, to show an enum field.</summary>
public enum Mood
{
    Calm,
    Curious,
    Bold,
}

/// <summary>Station 5: one field of every kind the Inspector draws. Select the cube during Play and
/// change them: the readout follows. Saved values come back in the next Play.</summary>
public sealed class FieldZoo : Behaviour
{
    [Header("Values")]
    public bool Toggle = true;

    [Range(0, 10)]
    public int Count = 3;

    [Min(0f)]
    public float Speed = 1.5f;

    [Multiline(2)]
    public string Note = "Fields in C#:\npublic and [SerializeField]";

    public Vector2 Size = new(1.0f, 2.0f);
    public Vector3 Offset = new(0.0f, 0.5f, 0.0f);
    public Color Tint = new(0.55f, 0.3f, 0.95f);
    public Mood Mood = Mood.Curious;

    [Header("References")]
    [Tooltip("Any actor in the scene.")]
    public Actor? Friend;

    [Tooltip("A component of an actor.")]
    public Light? Lamp;

    [Tooltip("A behaviour of an actor.")]
    public Watcher? Watcher;

    [Tooltip("A file of the project.")]
    public Texture? Icon;

    [Header("Lists")]
    public List<float> Steps = [0.5f, 1.0f, 2.0f];
    public List<string> Names = ["Ada", "Grace"];

    [HideInInspector]
    public int Hidden = 42;

    [SerializeField]
    private float _private = 0.25f;

    public string ReadoutName = "Fields readout / C#";

    private Text? _readout;
    private Renderer? _renderer;

    private void Start()
    {
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
        _renderer = GetComponent<Renderer>();
    }

    private void Update()
    {
        if (_renderer is not null)
        {
            _renderer.Color = Tint;
        }

        if (_readout is not null)
        {
            _readout.Value = $"C#  {(Toggle ? "on" : "off")}  count {Count}  speed {Speed:0.0}\nmood {Mood}  steps {string.Join(", ", Steps)}\n" +
                             $"friend {Friend?.Name ?? "none"}  lamp {(Lamp is null ? "none" : Lamp.Actor.Name)}\nwatcher {(Watcher is null ? "none" : Watcher.Actor.Name)}  icon {Icon?.Path ?? "none"}  private {_private:0.00}";
        }
    }
}
