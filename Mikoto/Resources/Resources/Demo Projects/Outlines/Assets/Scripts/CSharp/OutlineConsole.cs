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
/// Station 7. Each click gives the next actor an Outline while the game runs, and once all have
/// one, takes them away again.
/// </summary>
public sealed class OutlineConsole : Behaviour
{
    public Actor[] Targets = [];

    public float Width = 6.0f;

    [Tooltip("The group of the first one; the others count up from it.")]
    public uint FirstGroup = 70;

    private static readonly Color[] Colors =
    [
        new(1.0f, 0.35f, 0.3f, 1.0f),
        new(1.0f, 0.8f, 0.25f, 1.0f),
        new(0.35f, 0.75f, 1.0f, 1.0f),
    ];

    private int _outlined;

    private void OnMouseDown()
    {
        if (_outlined == Targets.Length)
        {
            foreach (Actor target in Targets)
            {
                target.RemoveComponent<Outline>();
            }

            _outlined = 0;
            return;
        }

        Outline outline = Targets[_outlined].AddComponent<Outline>()!;
        outline.Color = Colors[_outlined % Colors.Length];
        outline.Width = Width;
        outline.Group = FirstGroup + (uint)_outlined;
        ++_outlined;
    }
}
