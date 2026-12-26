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

/// <summary>Throws cannonballs, sets off blasts, drops the weight on the bridge, and repairs it all.</summary>
public sealed class Demolition : Behaviour
{
    private const string BreakableTag = "Breakable";
    private const int MostBalls = 24;
    private const float ThrowSpeed = 24;
    private const float ThrowHeight = 1.5f;
    private const float Reach = 80;
    private const float BlastRadius = 1.3f;
    private const float BlastPush = 7;
    private const float JoulesPerKilojoule = 1000;
    private const float PascalsPerMegapascal = 1e6f;

    public Actor? Cannonball;
    public Actor? Weight;
    public Actor? WeightRope;
    public Actor? WeightRing;
    public Actor? Bridge;
    public Actor? Player;
    public Actor? Camera;
    public Actor? Ball;

    private readonly List<Actor> _balls = [];
    private int _next;
    private float _blast = 12;
    private Vector3 _weightStart;
    private Vector3 _ringOffset;

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Button("Throw a cannonball", Throw, Key.T);
        panel.Button("Blast", Blast, Key.G);
        panel.Slider("Blast energy", 1, 60, "kJ", () => _blast, energy => _blast = energy, 1);
        panel.Button("Drop the weight", DropWeight, Key.N);
        panel.Slider("Bridge strength", 1, 10, "MPa", GetBridgeStrength, SetBridgeStrength, 0.5f);
        panel.Button("Repair everything", Repair, Key.B);
        panel.Readout("Loose pieces", () => Destruction.LoosePieceCount.ToString());
    });

    private void Start()
    {
        Cannonball?.SetActive(false);
        _weightStart = Weight?.Transform?.Position ?? Vector3.Zero;
        _ringOffset = (WeightRing?.Transform?.Position ?? Vector3.Zero) - _weightStart;
    }

    // The ring is bolted to the weight.
    private void LateUpdate()
    {
        if (Weight?.Transform is { } weight && WeightRing?.Transform is { } ring)
        {
            ring.Position = weight.Position + weight.Rotation * _ringOffset;
            ring.Rotation = weight.Rotation;
        }
    }

    private void Throw()
    {
        if (Cannonball is null || Camera?.Transform is not { } camera || Player?.Transform is not { } player)
        {
            return;
        }

        // From the hands of the player to what the camera looks at.
        Vector3 hands = player.Position + Vector3.Up * ThrowHeight;
        Vector3 forward = GetView(camera);
        Vector3 origin = GetAimStart(camera.Position, hands, forward);
        Vector3 target = Physics.Raycast(origin, forward, out RaycastHit hit, Reach) ? hit.Point : origin + forward * Reach;
        Vector3 direction = (target - hands).Normalized;
        Vector3 start = hands + direction;

        if (_balls.Count < MostBalls && Actor.Instantiate(Cannonball, start, Quaternion.Identity) is { } made)
        {
            _balls.Add(made);
        }

        Actor ball = _balls[_next];
        _next = (_next + 1) % MostBalls;
        ball.SetActive(true);
        ball.Transform!.Position = start;

        if (ball.GetComponent<Rigidbody>() is { } body)
        {
            body.Velocity = direction * ThrowSpeed;
            body.AngularVelocity = Vector3.Zero;
        }
    }

    private void Blast()
    {
        if (Camera?.Transform is not { } camera || Player?.Transform is not { } player)
        {
            return;
        }

        Vector3 view = GetView(camera);
        Vector3 origin = GetAimStart(camera.Position, player.Position + Vector3.Up * ThrowHeight, view);

        if (Physics.Raycast(origin, view, out RaycastHit hit, Reach))
        {
            Destruction.ApplyDamage(hit.Point, BlastRadius, _blast * JoulesPerKilojoule, BlastPush);
        }
    }

    // A camera looks against its forward axis.
    private static Vector3 GetView(Transform camera) => camera.Forward * -1;

    // The camera is behind the player: what is between them isn't meant.
    private static Vector3 GetAimStart(Vector3 camera, Vector3 player, Vector3 forward) =>
        camera + forward * (MathF.Max(Vector3.Dot(player - camera, forward), 0) + 1);

    private void DropWeight()
    {
        DemoStation.GoTo("Bridge");
        WeightRope?.SetActive(false);

        if (Weight?.GetComponent<Rigidbody>() is { } body)
        {
            body.IsKinematic = false;
        }
    }

    private float GetBridgeStrength() => (Bridge?.GetComponent<Destructible>()?.Strength ?? 0) / PascalsPerMegapascal;

    private void SetBridgeStrength(float strength)
    {
        if (Bridge?.GetComponent<Destructible>() is { } bridge)
        {
            bridge.Strength = strength * PascalsPerMegapascal;
        }
    }

    private void Repair()
    {
        foreach (Actor actor in Actor.FindActorsWithTag(BreakableTag))
        {
            actor.GetComponent<Destructible>()?.Repair();
        }

        foreach (Actor ball in _balls)
        {
            ball.SetActive(false);
        }

        if (Weight?.GetComponent<Rigidbody>() is { } body)
        {
            body.IsKinematic = true;
            Weight.Transform!.Position = _weightStart;
        }

        WeightRope?.SetActive(true);
        Ball?.GetComponent<WreckingBall>()?.PullBack();
    }
}
