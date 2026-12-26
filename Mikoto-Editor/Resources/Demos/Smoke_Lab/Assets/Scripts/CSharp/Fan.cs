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

/// <summary>A fan that blows along the way it faces.</summary>
public sealed class Fan : Behaviour
{
    private const float DegreesPerSecond = 1400;
    private const float Reach = 0.6f;

    [Tooltip("The actor whose smoke it blows.")]
    public string Smoke = "";

    [Tooltip("Metres per second.")]
    public float Speed = 6;

    private Smoke? _smoke;
    private bool _runs = true;
    private float _turning = 1;

    private void Awake() => Demo.AddControls(panel => panel.Switch("Fan runs", () => _runs, runs => _runs = runs, Key.F), 1);

    private void Start() => _smoke = Actor.Find(Smoke)?.GetComponent<Smoke>();

    private void Update()
    {
        _turning = Mathf.MoveTowards(_turning, _runs ? 1 : 0, Time.DeltaTime);
        Transform.Rotate(new Vector3(0, 0, DegreesPerSecond * _turning * Time.DeltaTime));

        if (_turning > 0)
        {
            Vector3 forward = new(0, 0, -1);
            _smoke?.Blow(Transform.Position + forward * Reach, forward * (Speed * _turning), Reach, 0);
        }
    }
}
