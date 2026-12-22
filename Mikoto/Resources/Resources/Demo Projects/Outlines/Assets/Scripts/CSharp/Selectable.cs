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
/// Station 6. A unit of a strategy game: outlined on its own while the pointer is over it, and
/// with every other selected one, as a single group, once it is clicked.
/// </summary>
public sealed class Selectable : Behaviour
{
    public Color Hovered = new(1.0f, 1.0f, 1.0f, 1.0f);
    public Color Selected = new(0.3f, 1.0f, 0.45f, 1.0f);

    [Tooltip("The group while hovered: a number of its own.")]
    public uint OwnGroup = 100;

    [Tooltip("The group while selected: the same for every unit.")]
    public uint SelectionGroup = 50;

    private Outline _outline = null!;
    private bool _hovered;
    private bool _selected;

    private void Start()
    {
        _outline = GetComponent<Outline>()!;
        Show();
    }

    private void OnMouseEnter()
    {
        _hovered = true;
        Show();
    }

    private void OnMouseExit()
    {
        _hovered = false;
        Show();
    }

    private void OnMouseDown()
    {
        _selected = !_selected;
        Show();
    }

    private void Show()
    {
        _outline.Enabled = _hovered || _selected;
        _outline.Color = _selected ? Selected : Hovered;
        _outline.Group = _selected ? SelectionGroup : OwnGroup;
    }
}
