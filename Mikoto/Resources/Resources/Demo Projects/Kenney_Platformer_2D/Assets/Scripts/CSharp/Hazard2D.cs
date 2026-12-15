using Mikoto;

/// <summary>Spikes: a trigger that costs the player a life.</summary>
public sealed class Hazard2D : Behaviour
{
    private void OnTriggerEnter(Collider other) => other.Actor.GetComponent<Player2D>()?.Hurt();

    private void OnTriggerStay(Collider other) => other.Actor.GetComponent<Player2D>()?.Hurt();
}
