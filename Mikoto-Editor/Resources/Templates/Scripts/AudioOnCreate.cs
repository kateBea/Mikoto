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

/// <summary>Plays an audio clip on this actor's AudioSource when Play starts.</summary>
/// <remarks>Add an AudioSource to the actor, add this behaviour and pick Clip in the Inspector.</remarks>
[RequireComponent(typeof(AudioSource))]
public sealed class AudioOnCreate : Behaviour
{
    [Tooltip("The clip to play; nothing plays while it is empty.")]
    public AudioClip? Clip;

    private void Start()
    {
        if (Clip is not null)
        {
            GetComponent<AudioSource>()?.PlayClip(Clip);
        }
    }
}
