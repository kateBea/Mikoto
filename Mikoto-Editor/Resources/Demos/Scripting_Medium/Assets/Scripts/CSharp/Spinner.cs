using Mikoto;

/// <summary>Station 2: turns about the up axis and bobs up and down, at speeds per second, so it
/// moves the same at any frame rate ( Time.DeltaTime ).</summary>
public sealed class Spinner : Behaviour
{
    [Tooltip("Degrees per second about the up axis.")]
    public float DegreesPerSecond = 90.0f;

    [Tooltip("Metres up and down from where it started.")]
    public float BobHeight = 0.25f;

    [Tooltip("Bobs per second.")]
    public float BobFrequency = 0.5f;

    private Vector3 _start;

    private void Start() => _start = Transform.LocalPosition;

    private void Update()
    {
        Transform.Rotate(new Vector3(0.0f, DegreesPerSecond * Time.DeltaTime, 0.0f));

        // Time.Elapsed is scaled seconds since Play started: a sine of it bobs smoothly.
        float height = BobHeight * MathF.Sin((float)Time.Elapsed * BobFrequency * 2.0f * Mathf.PI);
        Transform.LocalPosition = _start + Vector3.Up * height;
    }
}
