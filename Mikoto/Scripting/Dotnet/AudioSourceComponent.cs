namespace Mikoto;

/// <summary>Controls the clip authored on an AudioSourceComponent without replacing it.</summary>
public sealed class AudioSourceComponent : Component
{
    internal AudioSourceComponent(Entity entity) : base(entity)
    {
    }

    /// <summary>Sets linear gain, playback-rate pitch and running state while retaining the playback cursor.</summary>
    /// <param name="volume">Linear gain, sanitized by the audio backend.</param>
    /// <param name="pitch">Playback-rate multiplier; 1 is the original pitch.</param>
    /// <param name="playing">Starts a stopped source or stops a playing source.</param>
    /// <remarks>The scene owns clip, looping and spatial settings. Use only during live scene callbacks.</remarks>
    public void SetPlayback(float volume, float pitch, bool playing = true)
    {
        Entity.SetAudioPlayback(volume, pitch, playing);
    }
}
