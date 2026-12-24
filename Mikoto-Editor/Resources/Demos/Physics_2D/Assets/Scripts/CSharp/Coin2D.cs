using Mikoto;

/// <summary>A coin with a trigger circle: the runner touching it ( OnTriggerEnter, from Box2D's
/// sensor events ) collects it.</summary>
public sealed class Coin2D : Behaviour
{
    public static int Collected;

    private void OnTriggerEnter(Collider other)
    {
        if (other.Actor.GetComponent<Runner2D>() is null)
        {
            return;
        }

        ++Collected;
        Actor.SetActive(false);
    }
}
