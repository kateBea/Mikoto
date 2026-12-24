using Mikoto;

/// <summary>The level's exit: walking onto it asks the GameMode to end the level.</summary>
public sealed class Goal : Behaviour
{
    [Tooltip("The scene that opens next, relative to the project.")]
    public string NextScene = "Scene/Title.mktscn";

    public float FadeSeconds = 0.8f;

    private void OnTriggerEnter(Collider other)
    {
        if (other.Actor.Name.StartsWith("Player", StringComparison.Ordinal))
        {
            GameMode.Get<LevelMode>()?.Complete(NextScene, FadeSeconds);
        }
    }
}
