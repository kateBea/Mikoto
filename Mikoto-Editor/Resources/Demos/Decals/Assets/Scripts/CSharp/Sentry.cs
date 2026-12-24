using Mikoto;

/// <summary>Fires at random points of a target area every Interval seconds, leaving bullet holes
/// from the decal pool. The pool keeps at most Capacity spawned decals: past it the oldest are
/// recycled, as the counter shows.</summary>
public sealed class Sentry : Behaviour
{
    private const float Range = 40.0f;
    private const float FullTurn = 360.0f;

    public string BulletHole = "Assets/Decals/Bullet_Hole.mktdecal";

    [Tooltip("The centre of the area it aims at, in the world.")]
    public Vector3 Target = new(0.0f, 1.8f, 0.0f);

    [Tooltip("Half the area's width and height ( X and Y ); it faces the sentry.")]
    public Vector2 TargetHalfSize = new(3.5f, 1.4f);

    public float Interval = 0.35f;
    public float HoleSize = 0.14f;
    public float Lifetime = 12.0f;

    [Tooltip("The most spawned decals kept at once ( Decals.Capacity ).")]
    public int Capacity = 160;

    [Tooltip("A Text actor that shows the pool's count.")]
    public string CounterName = "Gallery counter";

    private readonly Random _random = new(5757);
    private Text? _counter;
    private float _wait;

    private void Start()
    {
        Decals.Capacity = (uint)Capacity;
        _counter = Actor.Find(CounterName)?.GetComponent<Text>();
    }

    private void Update()
    {
        _wait -= Time.DeltaTime;

        if (_wait <= 0.0f)
        {
            _wait += Interval;
            Fire();
        }

        if (_counter != null)
        {
            _counter.Value = $"Spawned decals: {Decals.Count} / {Decals.Capacity}";
        }
    }

    private void Fire()
    {
        Vector3 aim = Target + new Vector3(Spread(TargetHalfSize.X), Spread(TargetHalfSize.Y), 0.0f);
        Vector3 origin = Transform.Position;

        if (Physics.RaycastStatic(origin, (aim - origin).Normalized, out RaycastHit hit, Range))
        {
            Decals.Spawn(BulletHole, hit.Point, hit.Normal, HoleSize, _random.NextSingle() * FullTurn, Lifetime);
        }
    }

    private float Spread(float halfSize) => (_random.NextSingle() * 2.0f - 1.0f) * halfSize;
}
