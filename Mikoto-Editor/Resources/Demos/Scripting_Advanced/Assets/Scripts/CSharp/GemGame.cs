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

    public string HudName = "Game HUD";

    private enum State
    {
        Ready,
        Playing,
        Won,
        Lost,
    }

    private State _state = State.Ready;
    private Canvas? _hud;
    private PlayerHealth? _health;
    private float _timeLeft;

    private void Start()
    {
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _health = Player?.GetComponent<PlayerHealth>();
        Show("Walk into the arena and press Enter", "", "", "");
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.Return))
        {
            Begin();
        }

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

        string message = _state switch
        {
            State.Won => "You win! Enter plays again",
            State.Lost => lives <= 0 ? "The turrets got you. Enter tries again" : "Time is up. Enter tries again",
            _ => "",
        };

        Show(message, $"Gems left: {left}", $"Time: {MathF.Ceiling(_timeLeft):0}", $"Lives: {lives}");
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

    private void Show(string message, string gems, string time, string lives)
    {
        _hud?.SetText("Message", message);
        _hud?.SetText("Gems", gems);
        _hud?.SetText("Time", time);
        _hud?.SetText("Lives", lives);
    }
}
