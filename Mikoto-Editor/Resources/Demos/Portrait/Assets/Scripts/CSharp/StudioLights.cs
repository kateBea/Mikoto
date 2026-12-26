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

/// <summary>Switches between groups of lamps: one is on at a time.</summary>
public sealed class StudioLights : Behaviour
{
    [Tooltip("The groups' names. What comes after the slash is what the choice shows.")]
    public string[] Rigs = [];

    private Actor?[] _rigs = [];
    private int _shown;

    private void Awake()
    {
        _rigs = Array.ConvertAll(Rigs, Actor.Find);
        Demo.AddControls(panel => panel.Choice("Light", Array.ConvertAll(Rigs, name => name[(name.LastIndexOf('/') + 1)..].Trim()), () => _shown, Show, Key.Alpha1));
    }

    private void Start() => Show(0);

    private void Show(int shown)
    {
        _shown = shown;

        for (int rig = 0; rig < _rigs.Length; ++rig)
        {
            _rigs[rig]?.SetActive(rig == shown);
        }
    }
}
