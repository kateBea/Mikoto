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

/// <summary>Plays the film again or skips it, and keeps the guest seated once it is over.</summary>
[RequireComponent(typeof(SequencePlayer))]
public sealed class Film : Behaviour
{
    private const string Seated = "Sit_Floor_Idle";

    public Actor? Guest;

    private SequencePlayer _film = null!;
    private Animator? _guest;

    private void Awake()
    {
        _film = GetComponent<SequencePlayer>()!;
        _guest = Guest?.GetComponentInChildren<Animator>();

        Demo.AddControls(panel =>
        {
            panel.Button("Play the film again", Replay, Key.P);
            panel.Button("Skip to the end", Skip, Key.K);
            panel.Slider("Speed", 0.25f, 2, "x", () => _film.Speed, speed => _film.Speed = speed, 0.25f);
            panel.Readout("Film", () => _film.IsPlaying ? $"{_film.Time:0} of {_film.Duration:0} s" : "over");
        });
    }

    // The sequence gives the guest back to its own animation, in the same pose, so nothing is seen of it.
    private void OnSequenceFinished() => _guest?.CrossFade(Seated, 0);

    private void Replay()
    {
        _guest?.PlayGraph(0);
        _film.Stop();
        _film.Play();
    }

    private void Skip()
    {
        if (_film.IsPlaying)
        {
            _film.Skip();
        }
    }
}
