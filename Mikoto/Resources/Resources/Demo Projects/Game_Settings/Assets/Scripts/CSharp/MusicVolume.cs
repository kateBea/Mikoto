using Mikoto;

/// <summary>Applies the game's "Music" volume ( GameSettings.GetVolume ) to this actor's
/// AudioSource: named volumes are the game's to apply.</summary>
[RequireComponent(typeof(AudioSource))]
public sealed class MusicVolume : Behaviour
{
    public float BaseVolume = 0.6f;

    private AudioSource _source = null!;

    private void Start()
    {
        _source = GetComponent<AudioSource>()!;

        if (!_source.IsPlaying)
        {
            _source.Play();
        }
    }

    private void Update() => _source.Volume = BaseVolume * GameSettings.GetVolume("Music");
}
