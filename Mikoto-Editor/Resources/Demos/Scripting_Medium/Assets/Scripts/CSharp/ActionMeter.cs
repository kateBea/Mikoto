using Mikoto;

/// <summary>Station 6: reads the project's input actions ( Project Settings > Input actions )
/// instead of keys: Horizontal and Vertical move the puck on its pad, Jump flashes it. The same
/// actions work with the arrow keys, WASD or a gamepad.</summary>
public sealed class ActionMeter : Behaviour
{
    [Tooltip("Metres the puck goes from the pad's centre at full input.")]
    public float Reach = 0.35f;

    public string ReadoutName = "Actions readout / C#";

    private const float JumpHeight = 0.25f;
    private const float JumpDecay = 4.0f;

    private Vector3 _centre;
    private Text? _readout;
    private float _jump;

    private void Start()
    {
        _centre = Transform.LocalPosition;
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
    }

    private void Update()
    {
        float horizontal = Input.GetAxis("Horizontal");
        float vertical = Input.GetAxis("Vertical");

        if (Input.GetActionDown("Jump"))
        {
            _jump = 1.0f;
        }

        _jump = MathF.Max(0.0f, _jump - JumpDecay * Time.DeltaTime);
        Transform.LocalPosition = _centre + new Vector3(horizontal * Reach, _jump * JumpHeight, -vertical * Reach);

        if (_readout is not null)
        {
            _readout.Value = $"C#\nHorizontal {horizontal:+0.00;-0.00}\nVertical {vertical:+0.00;-0.00}\nJump {(Input.GetAction("Jump") ? "held" : "-")}";
        }
    }
}
