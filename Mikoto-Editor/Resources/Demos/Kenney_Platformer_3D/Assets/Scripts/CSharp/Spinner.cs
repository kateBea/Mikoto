using Mikoto;

/// <summary>Turns its actor about an axis ( coins, saws ).</summary>
public sealed class Spinner : Behaviour
{
    public Vector3 DegreesPerSecond = new(0.0f, 120.0f, 0.0f);

    private void Update()
    {
        Vector3 angles = Transform.LocalEulerAngles;
        Transform.LocalEulerAngles = angles + DegreesPerSecond * Time.DeltaTime;
    }
}
