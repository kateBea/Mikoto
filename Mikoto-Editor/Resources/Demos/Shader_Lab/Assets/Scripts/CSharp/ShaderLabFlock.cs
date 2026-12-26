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
/// A flock that lives on the graphics card. The birds are written here once; from then on Flock.slang moves them and
/// Birds.slang draws them, and nothing comes back.
/// </summary>
public sealed class ShaderLabFlock : Behaviour
{
    // The same as in Bird.slang, field by field.
    private struct Bird
    {
        public Vector3 Position;
        public float Beat;
        public Vector3 Velocity;
        public float Size;
    }

    // What Flock.slang divides the space into.
    private const int CellCount = 20 * 8 * 14;
    private const int CellSize = 24;

    private const int CornersPerBird = 12;
    private const float LongestStep = 1f / 30f;
    private const float FrightSeconds = 1.2f;
    private const float FrightReach = 14f;
    private const float VisitorReach = 4f;
    private const float FrightDistance = 12f;

    public ComputeShader Simulation = null!;
    public ShaderMaterial Look = null!;

    public int Count = 8000;

    [Tooltip("Half the size of the space they fly in, around this actor.")]
    public Vector3 Extent = new(20f, 7f, 13f);

    [Tooltip("The radius and the height of the tower below this actor.")]
    public Vector2 Tower = new(2.2f, 14.5f);

    private GraphicsBuffer<Bird> _now = null!;
    private GraphicsBuffer<Bird> _next = null!;
    private GraphicsBuffer<uint> _counts = null!;
    private GraphicsBuffer<uint> _cells = null!;
    private Transform _visitor = null!;
    private Vector3 _fright;
    private float _frightLeft;
    private float _speed = 7f;
    private float _together = 0.7f;

    private void Start()
    {
        _visitor = Actor.Find("Camera")!.Transform!;
        _now = new GraphicsBuffer<Bird>(MakeBirds());
        _next = new GraphicsBuffer<Bird>(Count);
        _counts = new GraphicsBuffer<uint>(CellCount);
        _cells = new GraphicsBuffer<uint>(CellCount * CellSize);

        Demo.AddKey("B", "Frighten the birds");
        Demo.AddControls(panel =>
        {
            panel.Readout("Birds", () => Graphics.IsSupported ? $"{Count:N0}, moved and drawn on the graphics card" : "They need Vulkan or Direct3D 12.");
            panel.Slider("Speed", 3f, 10f, " m/s", () => _speed, value => _speed = value);
            panel.Slider("Keep together", 0f, 3f, "", () => _together, value => _together = value);
            panel.Button("Frighten the birds", Frighten, Key.B);
        });
    }

    private void Update()
    {
        _frightLeft -= Time.DeltaTime;

        // A visitor who comes close frightens a few of them; the button frightens many.
        bool isFrightened = _frightLeft > 0f;
        Vector3 fright = isFrightened ? _fright : _visitor.Position;

        Simulation.Set("before", _now);
        Simulation.Set("after", _next);
        Simulation.Set("counts", _counts);
        Simulation.Set("cells", _cells);
        Simulation.Set("center", Transform.Position);
        Simulation.Set("extent", Extent);
        Simulation.Set("tower", new Vector4(Transform.Position.X, Transform.Position.Z, Tower.X, Tower.Y));
        Simulation.Set("fright", new Vector4(fright.X, fright.Y, fright.Z, isFrightened ? FrightReach : VisitorReach));
        Simulation.Set("deltaTime", MathF.Min(Time.DeltaTime, LongestStep));
        Simulation.Set("speed", _speed);
        Simulation.Set("together", _together);

        // Threads, not groups: one for each cell, then one for each bird.
        Simulation.Dispatch("ClearGrid", CellCount);
        Simulation.Dispatch("FillGrid", Count);
        Simulation.Dispatch("Fly", Count);
        (_now, _next) = (_next, _now);

        Look.Set("birds", _now);
        Graphics.DrawProcedural(Look, CornersPerBird, Count, Transform.Position, (Extent + Vector3.One) * 2f);
    }

    private void OnDestroy()
    {
        _now?.Dispose();
        _next?.Dispose();
        _counts?.Dispose();
        _cells?.Dispose();
    }

    private void Frighten()
    {
        _fright = _visitor.Position - _visitor.Forward * FrightDistance;
        _frightLeft = FrightSeconds;
    }

    private Bird[] MakeBirds()
    {
        System.Random random = new(7);
        Bird[] birds = new Bird[Count];

        float Next(float reach) => (random.NextSingle() * 2f - 1f) * reach;

        for (int index = 0; index < birds.Length; ++index)
        {
            birds[index] = new Bird
            {
                Position = Transform.Position + new Vector3(Next(Extent.X), Next(Extent.Y), Next(Extent.Z)) * 0.7f,
                Velocity = new Vector3(4f + Next(1f), Next(1f), Next(2f)),
                Beat = Next(MathF.PI),
                Size = 0.3f + random.NextSingle() * 0.14f,
            };
        }

        return birds;
    }
}
