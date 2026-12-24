using Mikoto;

/// <summary>Keeps an orthographic camera on the target horizontally, within the level's
/// bounds, easing towards it.</summary>
public sealed class CameraFollow2D : Behaviour
{
    public Actor? Target;

    public float MinX = 8.0f;
    public float MaxX = 32.0f;

    [Tooltip("How quickly the camera catches up: the fraction of the gap closed per second is 1 - e^-Sharpness.")]
    public float Sharpness = 6.0f;

    private void LateUpdate()
    {
        if (Target?.Transform is not Transform target)
        {
            return;
        }

        Vector3 position = Transform.Position;
        float goal = Math.Clamp(target.Position.X, MinX, MaxX);
        // Frame-rate independent easing: x += ( goal - x ) * ( 1 - e^( -k dt ) ).
        position.X += (goal - position.X) * (1.0f - MathF.Exp(-Sharpness * Time.DeltaTime));
        Transform.Position = position;
    }
}
