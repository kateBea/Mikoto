using Mikoto;

/// <summary>The project's Game Instance ( Project Settings > Game classes ): created when Play
/// starts, before any level, and kept until Play stops, across every LoadScene.</summary>
public sealed class FlowGame : GameInstance
{
    /// <summary>Seconds since Play started, kept across levels like everything here.</summary>
    public float PlayTime { get; private set; }

    private void Awake() => Debug.Log("FlowGame: the Game Instance starts ( Unreal's Init )");

    private void Update() => PlayTime += Time.UnscaledDeltaTime;

    private void OnDestroy() => Debug.Log($"FlowGame: the Game Instance ends after {PlayTime:0} s ( Unreal's Shutdown )");
}
