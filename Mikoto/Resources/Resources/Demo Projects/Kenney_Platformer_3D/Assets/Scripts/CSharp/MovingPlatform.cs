using Mikoto;

/// <summary>A platform that eases back and forth between where it starts and Offset from there.
/// Its kinematic body travels to each new position over a physics step, so riders come along.</summary>
public sealed class MovingPlatform : Behaviour
{
    public Vector3 Offset = new(0.0f, 0.0f, 4.0f);

    [Tooltip("Seconds for a full trip there and back.")]
    public float Period = 6.0f;

    [Tooltip("Where in the cycle it starts, 0 to 1.")]
    public float Phase;


    private Vector3 _start;
    private float _time;

    private void Start()
    {
        _start = Transform.Position;
        _time = Phase * Period;
    }

    private void Update()
    {
        _time += Time.DeltaTime;

        // A cosine ease: slow at the ends, fastest between.
        float blend = 0.5f - 0.5f * MathF.Cos(2.0f * MathF.PI * _time / Period);
        Transform.Position = _start + Offset * blend;
    }
}
