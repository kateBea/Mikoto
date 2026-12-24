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
/// Station 2. A statue that moves only while nobody looks: every time it leaves the view it
/// turns to the player and comes a step closer.
/// </summary>
public sealed class ShyStatue : Behaviour
{
    public Actor? Player;

    [Tooltip("Metres walked each time it is not looked at.")]
    public float Step = 1.2f;

    [Tooltip("It stops this far from the player, in metres.")]
    public float NearestDistance = 1.6f;

    private void OnBecameVisible()
    {
        EventLog.Write($"{Actor.Name}: OnBecameVisible");
    }

    private void OnBecameInvisible()
    {
        EventLog.Write($"{Actor.Name}: OnBecameInvisible");

        if (Player?.Transform is not { } player)
        {
            return;
        }

        Vector3 way = player.Position - Transform.Position;
        way.Y = 0.0f;
        float distance = way.Magnitude;

        if (distance > NearestDistance)
        {
            Transform.Position += way / distance * Mathf.Min(Step, distance - NearestDistance);
        }

        Transform.LookAt(new Vector3(player.Position.X, Transform.Position.Y, player.Position.Z));
    }
}
