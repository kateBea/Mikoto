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
/// Does what the hero does, on another skeleton. Both play the same graph; the engine carries the
/// Rogue's clips over to this character's joints, so all the script copies is numbers.
/// </summary>
[RequireComponent(typeof(Animator))]
public sealed class LabTwin : Behaviour
{
    public string HeroName = "Hero";

    private Animator _animator = null!;
    private LabHero? _hero;

    private void Start()
    {
        _animator = GetComponent<Animator>()!;
        _hero = Actor.Find(HeroName)?.GetComponent<LabHero>();

        if (_hero is not null)
        {
            _hero.Triggered += _animator.SetTrigger;
        }
    }

    private void OnDestroy()
    {
        if (_hero is not null)
        {
            _hero.Triggered -= _animator.SetTrigger;
        }
    }

    private void Update()
    {
        if (_hero is null)
        {
            return;
        }

        foreach (string speed in (string[])["Forward", "Side"])
        {
            _animator.SetFloat(speed, _hero.Animator.GetFloat(speed));
        }

        foreach (string state in (string[])["Grounded", "Aim"])
        {
            _animator.SetBool(state, _hero.Animator.GetFloat(state) > 0f);
        }
    }
}
