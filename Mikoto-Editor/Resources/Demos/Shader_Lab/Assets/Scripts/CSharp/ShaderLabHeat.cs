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
/// A thermal camera, as passes of the frame. Register says once what each step reads and writes; the engine finds the order,
/// waits where it has to, and shares the memory of the two textures.
/// </summary>
public sealed class ThermalPass(ComputeShader heat, ComputeShader blur, ShaderMaterial overlay, GraphicsBuffer sources) : RenderPass
{
    private static readonly Vector2 Across = new(1f, 0f);
    private static readonly Vector2 Down = new(0f, 1f);

    public override void Register(FrameGraph graph, View view)
    {
        PassResource first = graph.CreateTexture("Heat", view.Size / 2f, GraphicsFormat.R16Float);
        PassResource second = graph.CreateTexture("HeatBlurred", view.Size / 2f, GraphicsFormat.R16Float);
        heat.Set("heat", first);
        overlay.Set("heat", first);

        graph.AddTask(PassTask.Compute("Heat_Gather")
            .Reads(view.Depth)
            .Reads(view.Normals)
            .Reads(sources)
            .Writes(first)
            .Executes(context => context.DispatchPixels(heat, "Gather", first)));

        AddBlur(graph, "Heat_BlurAcross", first, second, Across);
        AddBlur(graph, "Heat_BlurDown", second, first, Down);

        graph.AddTask(PassTask.Raster("Heat_Overlay")
            .Reads(first)
            .ColorAttachment(view.Color)
            .Executes(context => context.DrawFullScreen(overlay)));
    }

    private void AddBlur(FrameGraph graph, string name, PassResource from, PassResource to, Vector2 direction) =>
        graph.AddTask(PassTask.Compute(name)
            .Reads(from)
            .Writes(to)
            .Executes(context =>
            {
                blur.Set("source", from);
                blur.Set("result", to);
                blur.Set("direction", direction);
                context.DispatchPixels(blur, "Main", to);
            }));
}

/// <summary>Turns the thermal camera on and off, tells it what is warm, and moves three warm balls around.</summary>
public sealed class ShaderLabHeat : Behaviour
{
    private const int WalkerCount = 3;
    private const float WalkerHeat = 0.75f;
    private const float WalkRadius = 1.9f;
    private const float WalkSpeed = 0.7f;

    // The fire, the tea, and the ice, which takes heat away.
    private static readonly Vector4[] Fixed = [new(17f, 0.7f, 16.9f, 1.6f), new(13.1f, 0.96f, 16.6f, 0.5f), new(13.9f, 0.95f, 16.7f, -0.35f)];

    public ComputeShader Heat = null!;
    public ComputeShader Blur = null!;
    public ShaderMaterial Overlay = null!;

    [Tooltip("What the walkers go around.")]
    public Vector3 Middle = new(14.6f, 0.45f, 14.4f);

    private readonly Vector4[] _warm = new Vector4[Fixed.Length + WalkerCount];
    private readonly Transform[] _walkers = new Transform[WalkerCount];
    private GraphicsBuffer<Vector4> _sources = null!;
    private ThermalPass _pass = null!;
    private bool _isOn;

    private void Start()
    {
        for (int index = 0; index < WalkerCount; ++index)
        {
            _walkers[index] = Actor.Find($"Warm walker {index + 1}")!.Transform!;
        }

        Fixed.CopyTo(_warm, 0);
        _sources = new GraphicsBuffer<Vector4>(_warm.Length);
        Heat.Set("sources", _sources);
        Heat.Set("sourceCount", _warm.Length);

        Overlay.Blend = DrawBlend.Alpha;
        _pass = new ThermalPass(Heat, Blur, Overlay, _sources);

        Demo.AddKey("H", "Thermal camera");
        Demo.AddControls(panel => panel.Switch("Thermal camera", () => _isOn, Turn, Key.H));
    }

    private void Update()
    {
        for (int index = 0; index < WalkerCount; ++index)
        {
            float angle = (float)Time.Elapsed * WalkSpeed + index * 2f * MathF.PI / WalkerCount;
            Vector3 place = Middle + new Vector3(MathF.Cos(angle), 0f, MathF.Sin(angle)) * WalkRadius;
            _walkers[index].Position = place;
            _warm[Fixed.Length + index] = new Vector4(place.X, place.Y, place.Z, WalkerHeat);
        }

        _sources.SetData(_warm);
    }

    private void OnDestroy()
    {
        Turn(false);
        _sources?.Dispose();
    }

    private void Turn(bool on)
    {
        if (on == _isOn)
        {
            return;
        }

        _isOn = on;

        if (on)
        {
            View.Main.AddPass(_pass, ViewStage.AfterToneMapping);
        }
        else
        {
            View.Main.RemovePass(_pass);
        }
    }
}
