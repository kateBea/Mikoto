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

/// <summary>A heavy ball on a rope. It waits to one side until it is let go, and can be pulled back.</summary>
public sealed class WreckingBall : Behaviour
{
    [Tooltip("Where the rope hangs from.")]
    public Vector3 Pivot;

    [Tooltip("A bar one meter long that is stretched from the pivot to the ball.")]
    public Actor? Rope;

    private Rigidbody _body = null!;
    private Vector3 _start;

    private void Awake() => Demo.AddControls(panel => panel.Button("Let the ball go", LetGo, Key.V), 2);

    private void Start()
    {
        _body = GetComponent<Rigidbody>()!;
        _start = Transform.Position;
    }

    private void LetGo()
    {
        DemoStation.GoTo("Wrecking ball");
        _body.IsKinematic = false;
    }

    private void LateUpdate()
    {
        if (Rope?.Transform is not { } rope)
        {
            return;
        }

        Vector3 along = Transform.Position - Pivot;
        rope.Position = Pivot + along * 0.5f;
        rope.Rotation = Quaternion.FromToRotation(Vector3.Up, along.Normalized);
        Vector3 scale = rope.LocalScale;
        scale.Y = along.Magnitude * 0.5f;
        rope.LocalScale = scale;
    }

    /// <summary>Pulls it back to where it started.</summary>
    public void PullBack()
    {
        _body.IsKinematic = true;
        Transform.Position = _start;
    }
}
