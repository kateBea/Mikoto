using Mikoto;

/// <summary>Station 2: a dynamic crate. V throws it up with an impulse ( Rigidbody.AddForce );
/// each landing flashes it and shows how hard it hit ( OnCollisionEnter ).</summary>
[RequireComponent(typeof(Rigidbody))]
public sealed class Bouncer : Behaviour
{
    [Tooltip("Newton-seconds upward.")]
    public float Impulse = 6.0f;

    public string ReadoutName = "Crate readout / C#";

    // How fast a flash fades, per second.
    private const float FlashDecay = 3.0f;

    private Rigidbody _body = null!;
    private Renderer? _renderer;
    private Text? _readout;
    private float _flash;
    private int _landings;

    private void Start()
    {
        _body = GetComponent<Rigidbody>()!;
        _renderer = GetComponent<Renderer>();
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.V))
        {
            // A small spin with the throw shows AddTorque as well.
            _body.AddForce(Vector3.Up * Impulse, ForceMode.Impulse);
            _body.AddTorque(new Vector3(0.0f, 0.5f, 0.3f), ForceMode.Impulse);
        }

        _flash = MathF.Max(0.0f, _flash - FlashDecay * Time.DeltaTime);

        if (_renderer is not null)
        {
            _renderer.EmissionColor = Color.White * _flash;
        }
    }

    private void OnCollisionEnter(Collision collision)
    {
        float speed = collision.RelativeVelocity.Magnitude;
        _flash = Mathf.Clamp01(speed / 5.0f);
        ++_landings;

        if (_readout is not null)
        {
            _readout.Value = $"C# crate: hit {collision.Actor?.Name}\nat {speed:0.0} m/s ( #{_landings} )";
        }
    }
}
