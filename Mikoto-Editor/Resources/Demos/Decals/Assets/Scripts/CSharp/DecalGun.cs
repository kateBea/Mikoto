using Mikoto;

/// <summary>Shoots where the camera looks: the left mouse button leaves a bullet hole and
/// ScorchKey a scorch mark. Each shot is a decal spawned at runtime ( Decals.Spawn ), laid on the
/// surface the ray hits and turned at random; it fades out once its lifetime is up.</summary>
public sealed class DecalGun : Behaviour
{
    private const float Range = 80.0f;
    private const float FullTurn = 360.0f;

    [Tooltip("The camera whose view the shots follow.")]
    public string CameraName = "Orbit camera";

    public string BulletHole = "Assets/Decals/Bullet_Hole.mktdecal";
    public string Scorch = "Assets/Decals/Scorch.mktdecal";
    public float BulletHoleSize = 0.18f;
    public float ScorchSize = 1.6f;

    [Tooltip("Seconds each mark stays before it fades out.")]
    public float Lifetime = 40.0f;

    public Key ScorchKey = Key.Q;

    private readonly Random _random = new(57);
    private Transform _camera = null!;

    private void Awake()
    {
        Demo.AddKey("Left mouse", "Bullet hole");
        Demo.AddKey("Q", "Scorch mark");
    }

    private void Start()
    {
        _camera = Actor.Find(CameraName)?.Transform ?? throw new InvalidOperationException($"{CameraName} is missing.");
    }

    private void Update()
    {
        if (Input.IsPointerOver && Input.GetMouseButtonDown(MouseButton.Left))
        {
            Shoot(BulletHole, BulletHoleSize);
        }

        if (Input.GetKeyDown(ScorchKey))
        {
            Shoot(Scorch, ScorchSize);
        }
    }

    private void Shoot(string asset, float size)
    {
        // The camera looks down its -Z axis. The static-only cast ignores the character in front.
        Vector3 view = _camera.Forward * -1.0f;

        if (Physics.RaycastStatic(_camera.Position, view, out RaycastHit hit, Range))
        {
            Decals.Spawn(asset, hit.Point, hit.Normal, size, _random.NextSingle() * FullTurn, Lifetime);
        }
    }
}
