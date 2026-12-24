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
/// Station 3, on the player. A character controller doesn't push bodies as hard as you may want:
/// OnControllerColliderHit comes for everything it touches, and pushes what has a dynamic
/// Rigidbody along the way it walks.
/// </summary>
public sealed class PushCrates : Behaviour
{
    [Tooltip("The speed crates are pushed to, in metres per second.")]
    public float PushSpeed = 2.5f;

    // The ground, and what the player stands on, has a normal steeper than this: it isn't pushed.
    private const float MaxPushedNormal = 0.5f;

    private double _nextLog;

    private void OnControllerColliderHit(ControllerHit hit)
    {
        if (hit.Normal.Y > MaxPushedNormal || hit.Actor?.GetComponent<Rigidbody>() is not { IsKinematic: false } body)
        {
            return;
        }

        Vector3 push = new(hit.MoveDirection.X, 0.0f, hit.MoveDirection.Z);
        body.Velocity = new Vector3(push.X * PushSpeed, body.Velocity.Y, push.Z * PushSpeed);

        // Every frame of a push would fill the log.
        if (Time.Elapsed >= _nextLog)
        {
            _nextLog = Time.Elapsed + 1.0f;
            EventLog.Write($"Player: OnControllerColliderHit with {hit.Actor!.Name}");
        }
    }
}
