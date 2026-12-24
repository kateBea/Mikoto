using Mikoto;

/// <summary>An orthographic camera that follows the player within the level's bounds.</summary>
public sealed class Follow2D : Behaviour
{
    public Actor? Target;
    public float MinX = 9.0f;
    public float MaxX = 50.0f;
    public float MinY = 5.0f;
    public float MaxY = 12.0f;

    [Tooltip("Exponential catch-up rate, per second.")]
    public float Sharpness = 6.0f;

    [Tooltip("The camera looks this far above the player's feet.")]
    public float LookHeight = 2.0f;

    private void LateUpdate()
    {
        if (Target?.Transform is not Transform target)
        {
            return;
        }

        Vector3 position = Transform.Position;
        float blend = 1.0f - MathF.Exp(-Sharpness * Time.UnscaledDeltaTime);
        position.X += (Math.Clamp(target.Position.X, MinX, MaxX) - position.X) * blend;
        position.Y += (Math.Clamp(target.Position.Y + LookHeight, MinY, MaxY) - position.Y) * blend;
        Transform.Position = position;
    }
}
