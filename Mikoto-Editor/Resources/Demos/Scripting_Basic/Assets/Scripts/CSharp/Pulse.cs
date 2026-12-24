using Mikoto;

/// <summary>Station 5: its fields show in the Inspector. Select the cube during Play and edit them:
/// the cube follows at once.</summary>
[RequireComponent(typeof(Renderer))]
public sealed class Pulse : Behaviour
{
    [Header("Look")]
    public Color Tint = new(0.55f, 0.3f, 0.95f);

    [Tooltip("Text shown above the cube.")]
    public string Label = "C#";

    [Header("Motion")]
    [Range(0f, 10f)]
    public float Speed = 2.0f;

    [Range(0f, 0.5f)]
    public float Amplitude = 0.2f;

    public bool Glow = true;

    private Renderer _renderer = null!;
    private Text? _label;
    private Vector3 _scale;

    private void Start()
    {
        _renderer = GetComponent<Renderer>()!;
        _label = Transform.Find("Label")?.Actor?.GetComponent<Text>();
        _scale = Transform.LocalScale;
    }

    private void Update()
    {
        float wave = MathF.Sin((float)Time.Elapsed * Speed);
        Transform.LocalScale = _scale * (1.0f + Amplitude * wave);
        _renderer.Color = Tint;
        _renderer.EmissionColor = Glow ? Tint * (0.5f + 0.5f * wave) : Color.Black;

        if (_label is not null)
        {
            _label.Value = Label;
        }
    }
}
