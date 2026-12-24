using Mikoto;

/// <summary>Station 6: edit this file during Play ( change Message's default below or the colour
/// in Update ) and save. The editor rebuilds the project in the background and swaps the class:
/// the running behaviour keeps its fields, so Count goes on from where it was.</summary>
public sealed class HotReload : Behaviour
{
    public string Message = "Edit HotReload.cs during Play";

    [Tooltip("Counts seconds; kept across reloads.")]
    public int Count;

    public string ReadoutName = "Reload readout / C#";

    private Text? _readout;
    private Renderer? _renderer;
    private float _second;

    private void Start()
    {
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
        _renderer = GetComponent<Renderer>();
    }

    private void Update()
    {
        _second += Time.DeltaTime;

        if (_second >= 1.0f)
        {
            _second -= 1.0f;
            ++Count;
        }

        // Change this colour and save during Play.
        if (_renderer is not null)
        {
            _renderer.EmissionColor = new Color(0.55f, 0.3f, 0.95f) * 0.5f;
        }

        if (_readout is not null)
        {
            _readout.Value = $"C#: {Message}\ncount {Count}";
        }
    }
}
