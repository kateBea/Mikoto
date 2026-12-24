using Mikoto;

/// <summary>A coin or gem with a trigger circle: the player collects it.</summary>
public sealed class Pickup2D : Behaviour
{
    public int Value = 1;
    public bool IsGem;

    private void OnTriggerEnter(Collider other)
    {
        if (other.Actor.GetComponent<Player2D>() is null)
        {
            return;
        }

        GameInstance.Get<PlatformerGame>()?.AddCoins(Value);
        Sound.Play(IsGem ? Sound.Gem : Sound.Coin);
        Actor.SetActive(false);
    }
}
