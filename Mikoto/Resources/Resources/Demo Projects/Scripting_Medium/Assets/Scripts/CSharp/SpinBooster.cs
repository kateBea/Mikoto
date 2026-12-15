using Mikoto;

/// <summary>Station 1: a second behaviour on the Spinner's actor. While B is held it reaches its
/// neighbour through GetComponent and speeds it up, and lights the cube.</summary>
[RequireComponent(typeof(Spinner))]
public sealed class SpinBooster : Behaviour
{
    [Range(1f, 10f)]
    public float BoostFactor = 4.0f;

    public Color BoostGlow = new(1.0f, 0.6f, 0.2f);

    private Spinner _spinner = null!;
    private Renderer? _renderer;
    private float _normalSpeed;

    private void Start()
    {
        // Behaviours of the same actor find each other like components ( Unity's GetComponent ).
        _spinner = GetComponent<Spinner>()!;
        _renderer = GetComponent<Renderer>();
        _normalSpeed = _spinner.DegreesPerSecond;
    }

    private void Update()
    {
        bool boosting = Input.GetKey(Key.B);
        _spinner.DegreesPerSecond = boosting ? _normalSpeed * BoostFactor : _normalSpeed;

        if (_renderer is not null)
        {
            _renderer.EmissionColor = boosting ? BoostGlow : Color.Black;
        }
    }
}
