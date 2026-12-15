using Mikoto;

/// <summary>The flag at the level's end: reaching it completes the level.</summary>
public sealed class Goal2D : Behaviour
{
    private void OnTriggerEnter(Collider other)
    {
        if (other.Actor.GetComponent<Player2D>() is not null)
        {
            LevelFlow.Current?.Complete();
        }
    }
}
