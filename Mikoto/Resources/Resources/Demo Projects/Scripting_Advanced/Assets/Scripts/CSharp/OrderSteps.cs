using Mikoto;

// Station 1: three behaviours on one actor, added in the order Third, First, Second. Each Update
// writes its name to the readout; ExecutionOrder ( Unity's DefaultExecutionOrder ) decides who
// runs first, whatever the order on the actor. The project's own table ( Preferences > Project >
// Script execution order ) can override it.

/// <summary>Runs before the default ( -100 ): starts the line.</summary>
[ExecutionOrder(-100), DisallowMultipleComponent]
public sealed class OrderFirst : Behaviour
{
    public string ReadoutName = "Order readout / C#";

    private Text? _readout;

    private void Awake() => _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();

    private void Update()
    {
        if (_readout is not null)
        {
            _readout.Value = $"C# frame {Time.FrameCount % 1000:000}\n1 OrderFirst ( -100 )";
        }
    }
}

/// <summary>The default order ( 0 ).</summary>
[DisallowMultipleComponent]
public sealed class OrderSecond : Behaviour
{
    public string ReadoutName = "Order readout / C#";

    private Text? _readout;

    private void Awake() => _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();

    private void Update()
    {
        if (_readout is not null)
        {
            _readout.Value += "\n2 OrderSecond ( 0 )";
        }
    }
}

/// <summary>Runs after the default ( 100 ): ends the line.</summary>
[ExecutionOrder(100), DisallowMultipleComponent]
public sealed class OrderThird : Behaviour
{
    public string ReadoutName = "Order readout / C#";

    private Text? _readout;

    private void Awake() => _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();

    private void Update()
    {
        if (_readout is not null)
        {
            _readout.Value += "\n3 OrderThird ( 100 )";
        }
    }
}
