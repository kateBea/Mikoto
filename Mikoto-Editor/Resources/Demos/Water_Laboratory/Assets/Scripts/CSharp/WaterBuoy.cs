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

/// <summary>A kinematic contact for the water: it wanders on its own, or is handed to IJKL
/// ( across ) and U/O ( up and down ). It only pushes the water; it does not float.</summary>
public sealed class WaterBuoy : Behaviour
{
    private const float MaxStep = 0.05f;

    [Tooltip("Metres per second when steered by hand.")]
    public float SteerSpeed = 3.0f;

    private Vector3 _start;
    private float _time;
    private bool _automatic = true;

    private void Awake()
    {
        Demo.AddControls(panel => panel.Switch("Buoy wanders", () => _automatic, automatic => _automatic = automatic, Key.T));
        Demo.AddKey("IJKL", "Steer the buoy");
        Demo.AddKey("U O", "Buoy up, down");
    }

    private void Start()
    {
        _start = Transform.LocalPosition;
    }

    private void Update()
    {
        float dt = Mathf.Clamp(Time.DeltaTime, 0.0f, MaxStep);

        if (_automatic)
        {
            // Two sines at unrelated rates trace a figure that rarely repeats, with a gentle bob.
            _time += dt;
            Transform.LocalPosition = _start + new Vector3(7.0f * MathF.Sin(_time * 0.45f), 0.18f * MathF.Sin(_time * 2.0f), 4.0f * MathF.Sin(_time * 0.7f));
            return;
        }

        Vector3 input = new(Axis(Key.J, Key.L), Axis(Key.O, Key.U), Axis(Key.I, Key.K));
        Transform.LocalPosition += input * (SteerSpeed * dt);
    }

    private static float Axis(Key negative, Key positive) => (Input.GetKey(positive) ? 1.0f : 0.0f) - (Input.GetKey(negative) ? 1.0f : 0.0f);
}
