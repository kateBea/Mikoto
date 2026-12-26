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

/// <summary>Conway's Game of Life. Two textures take turns: the shader reads the cells as they are and writes what comes next.</summary>
public sealed class ShaderLabLife : Behaviour
{
    private const float ThrowRadius = 7f;

    public ComputeShader Rules = null!;
    public ShaderMaterial Look = null!;

    public int Width = 256;
    public int Height = 160;
    public float StepsPerSecond = 12f;

    [Tooltip("Of the wall, in meters.")]
    public Vector2 Size = new(9.6f, 6f);

    private RenderTexture _now = null!;
    private RenderTexture _next = null!;
    private ShaderLabBoard _board = null!;
    private Transform _visitor = null!;
    private float _due;
    private uint _seed = 1;

    private void Start()
    {
        _visitor = Actor.Find("Camera")!.Transform!;
        _now = RenderTexture.Create(Width, Height, GraphicsFormat.RG16Float);
        _next = RenderTexture.Create(Width, Height, GraphicsFormat.RG16Float);
        _board = new ShaderLabBoard(Transform, Size, new Vector2(Width, Height));
        Seed();

        Demo.AddControls(panel =>
        {
            panel.Slider("Life: steps per second", 1f, 60f, "", () => StepsPerSecond, value => StepsPerSecond = value, 1f);
            panel.Button("Life: start again", Seed);
        });
    }

    private void Update()
    {
        _due += Time.DeltaTime * StepsPerSecond;
        Vector2? thrown = Input.IsPointerOver && Input.GetMouseButton(MouseButton.Left) ? _board.FindPixel(_visitor) : null;

        // One step in a frame is enough, even after a slow one.
        if (_due >= 1f)
        {
            _due = MathF.Min(_due - 1f, 1f);
            ++_seed;

            Rules.Set("throwIn", thrown is { } cell ? new Vector3(cell.X, cell.Y, ThrowRadius) : Vector3.Zero);
            Run("Step");
        }

        Look.Set("cells", _now);
        _board.Draw(Look);
    }

    private void OnDestroy()
    {
        _now?.Dispose();
        _next?.Dispose();
    }

    private void Seed()
    {
        ++_seed;
        Run("Seed");
    }

    private void Run(string entryPoint)
    {
        Rules.Set("before", _now);
        Rules.Set("after", _next);
        Rules.Set("seed", _seed);
        Rules.Dispatch(entryPoint, Width, Height);
        (_now, _next) = (_next, _now);
    }
}
