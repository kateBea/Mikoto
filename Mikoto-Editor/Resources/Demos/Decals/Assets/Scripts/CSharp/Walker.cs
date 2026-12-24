using Mikoto;

/// <summary>Walks a circle and leaves footprints: a decal spawned at every step, left and right
/// of the path, on whatever ground a ray finds under the foot. The footprints fade out after
/// Lifetime seconds.</summary>
public sealed class Walker : Behaviour
{
    // Footprint textures point their toes up the image; spawned decals lay the image's top along
    // local -Z, which a rotation of atan2( -z, x ) turns to face the walking direction.
    private const float GroundProbe = 1.0f;
    private const float GroundReach = 3.0f;

    public Vector3 Centre = new(0.0f, 0.0f, 0.0f);
    public float Radius = 3.0f;

    [Tooltip("Metres per second along the circle.")]
    public float Speed = 1.2f;

    public string Footprint = "Assets/Decals/Footprint.mktdecal";
    public float StepLength = 0.65f;

    [Tooltip("How far each foot is from the path's centre line.")]
    public float FootSpacing = 0.11f;

    public float FootprintSize = 0.32f;
    public float Lifetime = 14.0f;

    private float _angle;
    private float _travelled;
    private bool _left;

    private void Update()
    {
        _angle += Speed / Radius * Time.DeltaTime;

        Vector3 position = Centre + new Vector3(MathF.Cos(_angle), 0.0f, MathF.Sin(_angle)) * Radius;
        Vector3 direction = new Vector3(-MathF.Sin(_angle), 0.0f, MathF.Cos(_angle));

        // The character model faces +Z: turn it to the walking direction.
        Transform.Position = new Vector3(position.X, Transform.Position.Y, position.Z);
        Transform.LocalEulerAngles = new Vector3(0.0f, MathF.Atan2(direction.X, direction.Z) * Mathf.Rad2Deg, 0.0f);

        _travelled += Speed * Time.DeltaTime;

        if (_travelled >= StepLength)
        {
            _travelled -= StepLength;
            Step(position, direction);
        }
    }

    private void Step(Vector3 position, Vector3 direction)
    {
        Vector3 side = Vector3.Cross(Vector3.Up, direction).Normalized * (_left ? FootSpacing : -FootSpacing);
        _left = !_left;

        Vector3 probe = position + side + Vector3.Up * GroundProbe;

        if (Physics.RaycastStatic(probe, Vector3.Down, out RaycastHit hit, GroundReach))
        {
            float rotation = MathF.Atan2(-direction.Z, direction.X) * Mathf.Rad2Deg;
            Decals.Spawn(Footprint, hit.Point, hit.Normal, FootprintSize, rotation, Lifetime);
        }
    }
}
