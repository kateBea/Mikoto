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
/// Lists the moving actors on the HUD: where each one is while its cell is loaded, or that it is
/// away. Actor.Find gives nothing for an actor in an unloaded cell, and the same actor again once
/// it is back.
/// </summary>
public sealed class PartitionHud : Behaviour
{
    [Tooltip("The scene's cell size, in metres ( World Partition panel ).")]
    public float CellSize = 16.0f;

    public string PlayerName = "Player / WASD walk, Shift run, Space jump";
    public string[] Tracked = [];

    private Canvas _hud = null!;

    private void Start()
    {
        _hud = GetComponent<Canvas>()!;
    }

    private void Update()
    {
        if (Actor.Find(PlayerName)?.Transform is { } player)
        {
            _hud.SetText("Player", $"You are in cell {DescribeCell(player.Position)}");
        }

        for (int index = 0; index < Tracked.Length; ++index)
        {
            _hud.SetText($"Line {index}", Describe(Tracked[index]));
        }
    }

    private string Describe(string name)
    {
        if (Actor.Find(name) is not { } actor)
        {
            return $"{name}: away, its cell is not loaded";
        }

        string walked = actor.GetComponent<CellPatrol>() is { } patrol ? $", walked {patrol.Walked:0} m" : "";
        return $"{name}: here, cell {DescribeCell(actor.Transform!.Position)}{walked}";
    }

    private string DescribeCell(Vector3 position)
    {
        return $"( {Mathf.Floor(position.X / CellSize):0}, {Mathf.Floor(position.Z / CellSize):0} )";
    }
}
