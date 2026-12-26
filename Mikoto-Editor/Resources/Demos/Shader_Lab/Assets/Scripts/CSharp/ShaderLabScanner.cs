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

/// <summary>A laser scanner: Scan.slang sends rays through the scene, and ScanModel.slang draws where they ended, small, on the table.</summary>
public sealed class ScanPass(ComputeShader scan, ShaderMaterial look, GraphicsBuffer points, int capacity) : RenderPass
{
    private const int CornersPerPoint = 6;

    /// <summary>How many rays the next frame sends.</summary>
    public int RayCount { get; set; }

    public override void Register(FrameGraph graph, View view)
    {
        scan.Set("scene", view.Scene);

        graph.AddTask(PassTask.Compute("Scanner_Sweep")
            .Reads(view.Scene)
            .Writes(points)
            .Executes(context =>
            {
                if (RayCount > 0)
                {
                    context.Dispatch(scan, "Sweep", RayCount);
                }
            }));

        graph.AddTask(PassTask.Raster("Scanner_Model")
            .Reads(points)
            .ColorAttachment(view.Color)
            .DepthAttachment(view.Depth)
            .Executes(context => context.Draw(look, CornersPerPoint, capacity)));
    }
}

/// <summary>Turns the scanner, and counts what it has found by reading the buffer back.</summary>
public sealed class ShaderLabScanner : Behaviour
{
    private const int Capacity = 400_000;
    private const float RaysPerSecond = 40_000f;
    private const float CountSeconds = 1f;

    public ComputeShader Scan = null!;
    public ShaderMaterial Look = null!;

    [Tooltip("The middle of the model.")]
    public Vector3 Table;

    [Tooltip("Turns per second.")]
    public float Speed = 0.25f;

    private GraphicsBuffer<Vector4>? _points;
    private ScanPass? _pass;
    private Transform _head = null!;
    private float _turn;
    private float _rays;
    private uint _first;
    private float _nextCount;
    private int _found;

    private void Start()
    {
        _head = Actor.Find("Scanner / head")!.Transform!;

        Demo.AddControls(panel => panel.Readout("Scanner", () => _points is null ? "It needs a graphics card that traces rays." : $"{_found:N0} points"));

        if (!Graphics.SupportsRays)
        {
            return;
        }

        _points = new GraphicsBuffer<Vector4>(Capacity);
        Scan.Set("points", _points);
        Scan.Set("capacity", Capacity);
        Scan.Set("origin", Transform.Position);

        Look.Set("points", _points);
        Look.Set("origin", new Vector3(0f, 0f, 0f));
        Look.Set("table", Table);

        _pass = new ScanPass(Scan, Look, _points, Capacity);
        View.Main.AddPass(_pass, ViewStage.AfterTransparency);
    }

    private void Update()
    {
        float swept = Speed * 2f * MathF.PI * Time.DeltaTime;
        _turn += swept;
        _head.LocalEulerAngles = new Vector3(0f, _turn * Mathf.Rad2Deg, 0f);

        if (_points is null || _pass is null)
        {
            return;
        }

        _rays += RaysPerSecond * Time.DeltaTime;
        int count = (int)_rays;
        _rays -= count;

        Scan.Set("first", _first);
        Scan.Set("rayCount", count);
        Scan.Set("turn", _turn);
        Scan.Set("swept", swept);
        _pass.RayCount = count;
        _first += (uint)count;

        CountPoints();
    }

    private void OnDestroy()
    {
        if (_pass is not null)
        {
            View.Main.RemovePass(_pass);
        }

        _points?.Dispose();
    }

    // The answer comes a few frames later, and the game never waits for it.
    private void CountPoints()
    {
        if (Time.Elapsed >= _nextCount)
        {
            _nextCount = (float)Time.Elapsed + CountSeconds;
            _points!.ReadAsync(points => _found = points.Count(point => point.W > 0f));
        }
    }
}
