using Mikoto;

/// <summary>Station 4: N writes to the Console at each level ( Debug.Log, LogWarning, LogError ).</summary>
public sealed class Greeter : Behaviour
{
    private void Update()
    {
        if (!Input.GetKeyDown(Key.N))
        {
            return;
        }

        Debug.Log($"C# says hello from {Actor.Name} at {Time.Elapsed:0.0} s");
        Debug.LogWarning("C#: a warning, in yellow");
        Debug.LogError("C#: an error, in red ( nothing is wrong )");
    }
}
