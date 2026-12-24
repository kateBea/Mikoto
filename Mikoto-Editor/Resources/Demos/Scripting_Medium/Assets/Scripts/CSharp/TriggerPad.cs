using Mikoto;

/// <summary>Station 2: a trigger pad. Walk onto it: OnTriggerEnter lights it and names who came,
/// OnTriggerExit puts it out ( triggers report overlaps instead of colliding ).</summary>
public sealed class TriggerPad : Behaviour
{
    public Color LitColor = new(0.3f, 1.0f, 0.4f);
    public string ReadoutName = "Pad readout / C#";

    private Renderer? _renderer;
    private Text? _readout;
    private int _inside;

    private void Start()
    {
        _renderer = GetComponent<Renderer>();
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
        Show("C# pad: empty");
    }

    private void OnTriggerEnter(Collider other)
    {
        ++_inside;
        Show($"C# pad: {other.Actor.Name} came in");
    }

    private void OnTriggerExit(Collider other)
    {
        _inside = Math.Max(0, _inside - 1);
        Show($"C# pad: {other.Actor.Name} left");
    }

    private void Show(string message)
    {
        if (_renderer is not null)
        {
            _renderer.EmissionColor = _inside > 0 ? LitColor : Color.Black;
        }

        if (_readout is not null)
        {
            _readout.Value = message;
        }
    }
}
