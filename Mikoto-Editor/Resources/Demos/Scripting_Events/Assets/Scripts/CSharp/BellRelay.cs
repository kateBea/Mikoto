//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

using Mikoto;

/// <summary>
/// Station 5. Bells that ring one after the other: each starts the next when its own sound has
/// ended, however long that is.
/// </summary>
public sealed class BellRelay : Behaviour
{
    public Actor? Next;
    public Color Quiet = new(0.3f, 0.3f, 0.34f, 1.0f);
    public Color Ringing = new(1.0f, 0.8f, 0.3f, 1.0f);

    private AudioSource _sound = null!;
    private Renderer _renderer = null!;

    private void Start()
    {
        _sound = GetComponent<AudioSource>()!;
        _renderer = GetComponent<Renderer>()!;
    }

    private void Update()
    {
        _renderer.Color = _sound.IsPlaying ? Ringing : Quiet;
    }

    // Click any bell to start the round.
    private void OnMouseDown()
    {
        _sound.Play();
    }

    private void OnAudioFinished()
    {
        EventLog.Write($"{Actor.Name}: OnAudioFinished");
        Next?.GetComponent<AudioSource>()?.Play();
    }
}
