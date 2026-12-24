using Mikoto;

/// <summary>Starts its actor's looping AudioSource with Play.</summary>
[RequireComponent(typeof(AudioSource))]
public sealed class LoopingSound : Behaviour
{
    private void Start() => GetComponent<AudioSource>()!.Play();
}
