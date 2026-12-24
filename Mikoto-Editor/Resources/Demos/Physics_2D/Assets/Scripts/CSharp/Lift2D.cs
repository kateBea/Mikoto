using Mikoto;

/// <summary>Runs a SliderJoint's motor up and down between its limits, resting at each end.</summary>
[RequireComponent(typeof(SliderJoint))]
public sealed class Lift2D : Behaviour
{
    [Tooltip("Metres per second.")]
    public float Speed = 1.5f;

    [Tooltip("Seconds the lift waits at each end.")]
    public float RestSeconds = 1.5f;

    // How near a limit counts as there, in metres.
    private const float Arrival = 0.03f;

    private SliderJoint _slider = null!;
    private float _rest;
    private bool _goesUp = true;

    private void Start()
    {
        _slider = GetComponent<SliderJoint>()!;
        _slider.MotorMode = JointMotorMode.Velocity;
        _slider.MotorSpeed = Speed;
    }

    private void FixedUpdate()
    {
        bool arrived = _goesUp ? _slider.Position >= _slider.MaxDistance - Arrival : _slider.Position <= _slider.MinDistance + Arrival;

        if (!arrived)
        {
            _rest = 0.0f;
            return;
        }

        _rest += Time.DeltaTime;

        if (_rest >= RestSeconds)
        {
            _goesUp = !_goesUp;
            _slider.MotorSpeed = _goesUp ? Speed : -Speed;
        }
    }
}
