using Mikoto;

/// <summary>One-shot sounds from the pack ( converted to WAV in Assets/Audio ), played on the
/// scene's "Sounds" actor, a non-spatial audio source.</summary>
public static class Sound
{
    public const string Coin = "sfx_coin";
    public const string Gem = "sfx_gem";
    public const string Jump = "sfx_jump";
    public const string JumpHigh = "sfx_jump-high";
    public const string Hurt = "sfx_hurt";
    public const string Stomp = "sfx_bump";
    public const string Vanish = "sfx_disappear";
    public const string Win = "sfx_magic";
    public const string Select = "sfx_select";

    private const string SourceName = "Sounds";

    public static void Play(string name)
    {
        // Each sound takes over the source; a few overlapping effects are not missed in a demo.
        Actor.Find(SourceName)?.GetComponent<AudioSource>()?.PlayClip($"Assets/Audio/{name}.wav");
    }
}
