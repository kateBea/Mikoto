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
/// Station 8. Balls rest on a floor of another layer. Each click changes whether the two layers
/// collide: the balls fall through, or stay.
/// </summary>
public sealed class LayerGate : Behaviour
{
    [Tooltip("The layers of the balls and of the floor ( Project Settings > Tags and layers ).")]
    public string BallLayer = "Balls";
    public string FloorLayer = "Gate";

    [Tooltip("Balls below this height start again from the top, in metres.")]
    public float ResetHeight = 0.7f;

    public Actor[] Balls = [];

    private readonly List<Vector3> _starts = [];

    private void Start()
    {
        foreach (Actor ball in Balls)
        {
            _starts.Add(ball.Transform!.Position);
        }
    }

    private void OnMouseDown()
    {
        int balls = LayerMask.NameToLayer(BallLayer);
        int floor = LayerMask.NameToLayer(FloorLayer);
        bool ignore = !Physics.GetIgnoreLayerCollision(balls, floor);
        Physics.IgnoreLayerCollision(balls, floor, ignore);
        EventLog.Write($"IgnoreLayerCollision( {BallLayer}, {FloorLayer}, {ignore} )");

        // A sleeping body doesn't notice that its floor is gone.
        foreach (Actor ball in Balls)
        {
            ball.GetComponent<Rigidbody>()!.WakeUp();
        }
    }

    private void Update()
    {
        for (int index = 0; index < Balls.Length; ++index)
        {
            Transform ball = Balls[index].Transform!;

            if (ball.Position.Y < ResetHeight)
            {
                ball.Position = _starts[index];
                Balls[index].GetComponent<Rigidbody>()!.Velocity = Vector3.Zero;
            }
        }
    }
}
