using Mikoto;

/// <summary>The game ( C# ): collect every gem before the time runs out, without losing your
/// lives to the turrets. The gems are Lua behaviours that hide themselves when picked up; the
/// turrets are C++. This class only reads the scene: how many gems are still active, and the
/// player's PlayerHealth. Enter starts or restarts a round.</summary>
public sealed class GemGame : Behaviour
{
    public GameRules? Rules;

    [Tooltip("The parent of the gems.")]
    public Actor? Gems;

    public Actor? Player;

    [Tooltip("Where Enter puts the player.")]
    public Actor? StartPoint;

    private enum State
    {
        Ready,
        Playing,
        Won,
        Lost,
    }

    private State _state = State.Ready;
    private string _message = "walk into the arena and press Enter";
    private PlayerHealth? _health;
    private float _timeLeft;

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Button("Start the gem game", Begin, Key.Return);
        panel.Readout("Game", () => _message);
        panel.Readout("Gems left", () => CountGems().ToString());
        panel.Readout("Time", () => $"{MathF.Ceiling(_timeLeft):0} s");
        panel.Readout("Lives", () => (_health?.Lives ?? 0).ToString());
    });

    private void Start()
    {
        _health = Player?.GetComponent<PlayerHealth>();
    }

    private void Update()
    {
        if (_state != State.Playing)
        {
            return;
        }

        _timeLeft = MathF.Max(0.0f, _timeLeft - Time.DeltaTime);
        int left = CountGems();
        int lives = _health?.Lives ?? 0;

        if (left == 0)
        {
            _state = State.Won;
        }
        else if (_timeLeft <= 0.0f || lives <= 0)
        {
            _state = State.Lost;
        }

        _message = _state switch
        {
            State.Won => "you win",
            State.Lost => lives <= 0 ? "the turrets got you" : "time is up",
            _ => "collect the gems",
        };
    }

    private void Begin()
    {
        float limit = Rules?.TimeLimit ?? 60.0f;
        _timeLeft = limit;
        _health?.Restore(Rules?.Lives ?? 3, Rules?.Shield ?? 1.0f);

        if (Gems?.Transform is { } gems)
        {
            for (int index = 0; index < gems.ChildCount; ++index)
            {
                gems.GetChild(index)?.Actor?.SetActive(true);
            }
        }

        if (Player?.Transform is { } player && StartPoint?.Transform is { } start)
        {
            player.Position = start.Position;
        }

        _state = State.Playing;
        _message = "collect the gems";
    }

    private int CountGems()
    {
        int count = 0;

        if (Gems?.Transform is { } gems)
        {
            for (int index = 0; index < gems.ChildCount; ++index)
            {
                if (gems.GetChild(index)?.Actor is { ActiveSelf: true })
                {
                    ++count;
                }
            }
        }

        return count;
    }
}
