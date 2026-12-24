using Mikoto;

/// <summary>E turns the motor of a HingeJoint the other way.</summary>
[RequireComponent(typeof(HingeJoint))]
public sealed class Paddle2D : Behaviour
{
    private HingeJoint _hinge = null!;

    /// <summary>The paddle's angle in degrees, for the HUD.</summary>
    public float Angle => _hinge.Angle;

    private void Awake() => _hinge = GetComponent<HingeJoint>()!;

    private void Update()
    {
        if (Input.GetKeyDown(Key.E))
        {
            _hinge.MotorSpeed = -_hinge.MotorSpeed;
        }
    }
}
