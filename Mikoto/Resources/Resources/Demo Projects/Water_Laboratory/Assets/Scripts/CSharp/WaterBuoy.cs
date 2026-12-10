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

// Kinematic test contact; deliberately no buoyancy/boat physics claims.
public sealed class WaterBuoy : EntityScript
{
    private Vector3 _start;
    private float _time;
    private bool _automatic = true;
    private bool _previousToggle;

    public override void OnCreate()
    {
        _start = Position;
    }

    public override void OnUpdate(float timeStep)
    {
        bool focused = Input.IsFocused;
        bool toggle = focused && Input.IsKeyPressed(KeyCode.T);
        if (toggle && !_previousToggle)
        {
            _automatic = !_automatic;
        }
        _previousToggle = toggle;
        float dt = Math.Clamp(timeStep, 0, .05f);
        if (_automatic)
        {
            _time += dt;
            Position = _start + new Vector3(7 * MathF.Sin(_time * .45f), .18f * MathF.Sin(_time * 2), 4 * MathF.Sin(_time * .7f));
        }
        else if (focused)
        {
            float x = (Input.IsKeyPressed(KeyCode.L) ? 1 : 0) - (Input.IsKeyPressed(KeyCode.J) ? 1 : 0);
            float z = (Input.IsKeyPressed(KeyCode.K) ? 1 : 0) - (Input.IsKeyPressed(KeyCode.I) ? 1 : 0);
            float y = (Input.IsKeyPressed(KeyCode.U) ? 1 : 0) - (Input.IsKeyPressed(KeyCode.O) ? 1 : 0);
            Position += new Vector3(x, y, z) * (3 * dt);
        }
    }
}
