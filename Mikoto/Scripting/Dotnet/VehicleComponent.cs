namespace Mikoto;

/// <summary>Script-driven inputs for a simulated vehicle whose forward direction is local +Z.</summary>
public sealed class VehicleComponent : Component
{
    internal VehicleComponent(Entity entity) : base(entity) { }

    /// <summary>Signed chassis speed along its forward axis, in meters per second.</summary>
    public float ForwardSpeed => Entity.GetVehicleSpeed();

    /// <summary>World velocity in metres per second, including lateral motion and jumping.</summary>
    public Vector3 Velocity => Entity.GetVehicleVelocity();

    /// <summary>Teleports the vehicle to a local pose and clears momentum and driving inputs.</summary>
    /// <param name="position">Position in metres relative to the parent; normally use an unparented chassis.</param>
    /// <param name="rotation">Euler rotation in degrees, matching TransformComponent.</param>
    /// <remarks>The next normal physics synchronization applies the change, retaining wheel constraints.</remarks>
    public void ResetPose(Vector3 position, Vector3 rotation) => Entity.ResetVehiclePose(position, rotation);

    /// <summary>Updates the vehicle's transient controls without recreating its physics constraint.</summary>
    /// <param name="throttle">Reverse to forward drive, clamped to [-1, 1].</param>
    /// <param name="steering">Left to right steering, clamped to [-1, 1].</param>
    /// <param name="brake">Service-brake pressure, clamped to [0, 1].</param>
    /// <param name="handBrake">Handbrake pressure, clamped to [0, 1].</param>
    /// <remarks>Call every update, including zero inputs when released. Access requires a live scene callback.</remarks>
    public void SetInputs(float throttle, float steering, float brake, float handBrake = 0.0f)
        => Entity.SetVehicleInputs(throttle, steering, brake, handBrake);
}
