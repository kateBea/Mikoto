using Mikoto;

/// <summary>Station 3: T sets the game's time scale to Scale and back to 1. Scaled time
/// ( DeltaTime, Elapsed, FixedUpdate, coroutine waits ) slows down; unscaled time does not.
/// The readout counts FixedUpdate calls per scaled and per real second.</summary>
public sealed class TimeControl : Behaviour
{
    [Range(0.05f, 1f)]
    public float Scale = 0.25f;

    public string ReadoutName = "Time readout / C#";

    private const Key ToggleKey = Key.T;

    private Text? _readout;
    private int _fixedSteps;
    private int _fixedPerSecond;
    private float _window;

    private void Start() => _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();

    private void FixedUpdate() => ++_fixedSteps;

    private void Update()
    {
        if (Input.GetKeyDown(ToggleKey))
        {
            // The time scale is the game's, not this behaviour's: the other languages see it too.
            Time.TimeScale = Time.TimeScale < 1.0f ? 1.0f : Scale;
        }

        // A window of one real second.
        _window += Time.UnscaledDeltaTime;

        if (_window >= 1.0f)
        {
            _fixedPerSecond = _fixedSteps;
            _fixedSteps = 0;
            _window -= 1.0f;
        }

        if (_readout is not null)
        {
            _readout.Value = $"C#  ( T )\nTimeScale {Time.TimeScale:0.00}\nElapsed {Time.Elapsed:0.0} s\nUnscaled {Time.UnscaledElapsed:0.0} s\n" +
                             $"FixedUpdate {_fixedPerSecond} per real s";
        }
    }
}
