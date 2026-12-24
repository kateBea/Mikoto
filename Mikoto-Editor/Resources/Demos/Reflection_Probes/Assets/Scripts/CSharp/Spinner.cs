using Mikoto;

/// <summary>Turns the actor about its up axis and bobs it up and down, so a realtime reflection
/// probe has something moving to follow.</summary>
public sealed class Spinner : Behaviour
{
    public float DegreesPerSecond = 45.0f;

    [Tooltip("Metres up and down from where it starts.")]
    public float Bob = 0.4f;

    [Tooltip("Seconds for one bob up and down.")]
    public float BobPeriod = 3.0f;

    private Vector3 _start;
    private float _time;

    private void Start()
    {
        _start = Transform.Position;
    }

    private void Update()
    {
        _time += Time.DeltaTime;
        Transform.Rotate(new Vector3(0.0f, DegreesPerSecond * Time.DeltaTime, 0.0f));
        Transform.Position = _start + new Vector3(0.0f, Bob * MathF.Sin(2.0f * MathF.PI * _time / BobPeriod), 0.0f);
    }
}
