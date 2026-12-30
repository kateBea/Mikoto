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

/// <summary>Turns, and disappears when the player walks into it. Its collider has to be a trigger.</summary>
public sealed class Collectible : Behaviour
{
    // The number left in the scene; the same for all of them.
    private static int _remaining;

    public float DegreesPerSecond = 120.0f;

    [Tooltip("Only an actor whose name starts like this can take it.")]
    public string TakenBy = "Player";

    // Awake runs before any of them can be taken.
    private void Awake() => _remaining++;

    private void OnDestroy() => _remaining = 0;

    private void Update() => Transform.Rotate(new Vector3(0.0f, DegreesPerSecond * Time.DeltaTime, 0.0f));

    private void OnTriggerEnter(Collider other)
    {
        if (!other.Actor.Name.StartsWith(TakenBy, StringComparison.Ordinal))
        {
            return;
        }

        _remaining--;
        Debug.Log(_remaining > 0 ? $"{_remaining} left." : "That was the last one!");
        Actor.SetActive(false);
    }
}
