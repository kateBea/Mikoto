using Mikoto;

/// <summary>Station 2: sweeps from side to side and casts a ray along its forward axis
/// ( Physics.Raycast ). The beam stretches to what it hits and the marker sits on the hit point.</summary>
public sealed class LaserScanner : Behaviour
{
    [Tooltip("Degrees to each side of the start.")]
    public float SweepDegrees = 35.0f;

    [Tooltip("Sweeps per second.")]
    public float SweepSpeed = 0.25f;

    public float MaxDistance = 12.0f;

    [Header("Scene")]
    public string BeamName = "Laser beam / C#";
    public string MarkerName = "Laser hit / C#";
    public string ReadoutName = "Laser readout / C#";

    // The beam's thickness, and how far in front of the scanner the ray starts ( clear of its collider ).
    private const float BeamWidth = 0.02f;
    private const float MuzzleOffset = 0.45f;

    private Transform? _beam;
    private Transform? _marker;
    private Text? _readout;
    private float _startYaw;

    private void Start()
    {
        _beam = Actor.Find(BeamName)?.Transform;
        _marker = Actor.Find(MarkerName)?.Transform;
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
        _startYaw = Transform.LocalEulerAngles.Y;
    }

    private void Update()
    {
        float yaw = _startYaw + SweepDegrees * MathF.Sin((float)Time.Elapsed * SweepSpeed * 2.0f * Mathf.PI);
        Transform.LocalEulerAngles = new Vector3(0.0f, yaw, 0.0f);

        Vector3 forward = Transform.Forward;
        Vector3 origin = Transform.Position + forward * MuzzleOffset;
        bool hit = Physics.Raycast(origin, forward, out RaycastHit result, MaxDistance);
        float distance = hit ? result.Distance : MaxDistance;

        if (_beam is not null)
        {
            _beam.Position = origin + forward * (distance * 0.5f);
            _beam.Rotation = Transform.Rotation;
            _beam.LocalScale = new Vector3(BeamWidth, BeamWidth, distance * 0.5f);
        }

        if (_marker is not null)
        {
            _marker.Position = hit ? result.Point : origin + forward * MaxDistance;
        }

        if (_readout is not null)
        {
            _readout.Value = hit ? $"C# ray hit: {result.Actor?.Name}\n{result.Distance:0.00} m" : "C# ray: nothing";
        }
    }
}
