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

/// <summary>Shows as many rows of dragons as chosen.</summary>
public sealed class DragonRows : Behaviour
{
    private const int DragonsPerRow = 20;
    private const float TrianglesPerDragon = 0.871306f;

    private readonly List<Actor> _rows = [];
    private int _shown;

    private void Awake()
    {
        while (Actor.Find($"Row {_rows.Count + 1}") is { } row)
        {
            _rows.Add(row);
        }

        _shown = _rows.Count;

        Demo.AddControls(panel =>
        {
            panel.Slider("Dragons", 0, DragonsPerRow * _rows.Count, "", () => DragonsPerRow * _shown, count => Show((int)count / DragonsPerRow), DragonsPerRow);
            panel.Readout("In the scene", () => $"{(DragonsPerRow * _shown + 1) * TrianglesPerDragon:N0} million triangles");
        });
    }

    private void Show(int count)
    {
        _shown = count;

        for (int row = 0; row < _rows.Count; ++row)
        {
            _rows[row].SetActive(row < count);
        }
    }
}
