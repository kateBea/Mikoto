using Mikoto;

/// <summary>Station 4: throws balls from a pool. It makes copies of its hidden template with
/// Actor.Instantiate until the pool is full, then reuses the oldest ( SetActive ) instead of
/// making more. X destroys the pool ( Actor.Destroy ) and it fills again.</summary>
public sealed class Fountain : Behaviour
{
    [Range(1, 32)]
    public int PoolSize = 12;

    [Tooltip("Seconds between balls.")]
    public float Interval = 0.35f;

    [Tooltip("Metres per second upward, with a little scatter.")]
    public float LaunchSpeed = 5.0f;

    public string ReadoutName = "Pool readout / C#";

    private const float Scatter = 0.8f;
    private const float SpawnHeight = 0.6f;

    private readonly List<Actor> _pool = [];
    private readonly Random _random = new(46);
    private Actor _template = null!;
    private Text? _readout;
    private float _untilNext;
    private int _next;
    private int _made;

    private void Start()
    {
        _template = Transform.Find("Ball template")?.Actor ?? throw new InvalidOperationException("Ball template is missing.");
        _template.SetActive(false);
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.X))
        {
            foreach (Actor ball in _pool)
            {
                Actor.Destroy(ball);
            }

            _pool.Clear();
            _next = 0;
        }

        _untilNext -= Time.DeltaTime;

        if (_untilNext <= 0.0f)
        {
            _untilNext = Interval;
            Throw();
        }

        if (_readout is not null)
        {
            _readout.Value = $"C# pool: {_pool.Count}/{PoolSize}\nmade {_made} in all";
        }
    }

    private void Throw()
    {
        Vector3 position = Transform.Position + Vector3.Up * SpawnHeight;
        Actor ball;

        if (_pool.Count < PoolSize)
        {
            ball = Actor.Instantiate(_template, position, Quaternion.Identity)!;
            _pool.Add(ball);
            ++_made;
        }
        else
        {
            // Reuse the oldest: no new actor, no garbage.
            ball = _pool[_next];
            _next = (_next + 1) % _pool.Count;
            ball.Transform!.Position = position;
        }

        ball.SetActive(true);
        Vector3 scatter = new((float)(_random.NextDouble() * 2.0 - 1.0) * Scatter, 0.0f, (float)(_random.NextDouble() * 2.0 - 1.0) * Scatter);

        if (ball.GetComponent<Rigidbody>() is { } body)
        {
            body.Velocity = Vector3.Up * LaunchSpeed + scatter;
        }
    }
}
