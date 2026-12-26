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

/// <summary>Chooses how large the grid of cubes is. Its children are shells: each holds the cubes that the next larger grid adds.</summary>
public sealed class CubeGrid : Behaviour
{
    private const int CubesPerShell = 10;

    [Tooltip("Cubes along each side at the start.")]
    public int Side = 40;

    private Actor[] _shells = [];

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Slider("Cubes per side", CubesPerShell, CubesPerShell * _shells.Length, "", () => Side, side => Show((int)side), CubesPerShell);
        panel.Readout("Cubes", () => $"{Side * Side * Side:N0}");
    });

    private void OnEnable()
    {
        _shells = [.. Enumerable.Range(0, Transform.ChildCount).Select(shell => Transform.GetChild(shell)!.Actor)];
        Show(Side);
    }

    private void Show(int side)
    {
        Side = side;

        for (int shell = 0; shell < _shells.Length; ++shell)
        {
            _shells[shell].SetActive(shell * CubesPerShell < side);
        }
    }
}
