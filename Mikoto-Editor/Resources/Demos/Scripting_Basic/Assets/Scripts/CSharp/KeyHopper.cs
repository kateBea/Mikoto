using Mikoto;

/// <summary>Station 3: hops while its key is held and shows what Input reads: the key, the mouse
/// position and the left mouse button.</summary>
public sealed class KeyHopper : Behaviour
{
    public Key HopKey = Key.J;

    [Tooltip("The Text actor that shows the input.")]
    public string ReadoutName = "Input readout / C#";

    [Tooltip("Metres per second of the hop.")]
    public float HopSpeed = 3.0f;

    private const float Gravity = 9.81f;

    private Text? _readout;
    private Vector3 _ground;
    private float _height;
    private float _velocity;

    private void Start()
    {
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
        _ground = Transform.LocalPosition;
    }

    private void Update()
    {
        float dt = Time.DeltaTime;

        // A hop starts on the ground while the key is held, then falls under gravity.
        if (Input.GetKey(HopKey) && _height <= 0.0f)
        {
            _velocity = HopSpeed;
        }

        _velocity -= Gravity * dt;
        _height = MathF.Max(0.0f, _height + _velocity * dt);
        Transform.LocalPosition = _ground + Vector3.Up * _height;

        if (_readout is not null)
        {
            Vector2 mouse = Input.MousePosition;
            _readout.Value = $"C#: hold {HopKey}\n{HopKey} held: {(Input.GetKey(HopKey) ? "yes" : "no")}\n" +
                $"mouse: {mouse.X:0}, {mouse.Y:0}\nleft button: {(Input.GetMouseButton(MouseButton.Left) ? "down" : "up")}";
        }
    }
}
