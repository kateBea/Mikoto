using Mikoto;

/// <summary>Eases back and forth between where it starts and Offset from there. Its children,
/// decals included, travel with it.</summary>
public sealed class Shuttle : Behaviour
{
    public Vector3 Offset = new(6.0f, 0.0f, 0.0f);

    [Tooltip("Seconds for a full trip there and back.")]
    public float Period = 8.0f;

    private Vector3 _start;
    private float _time;

    private void Start()
    {
        _start = Transform.Position;
    }

    private void Update()
    {
        _time += Time.DeltaTime;

        // A cosine ease: slow at the ends, fastest between.
        float blend = 0.5f - 0.5f * MathF.Cos(2.0f * MathF.PI * _time / Period);
        Transform.Position = _start + Offset * blend;
    }
}
