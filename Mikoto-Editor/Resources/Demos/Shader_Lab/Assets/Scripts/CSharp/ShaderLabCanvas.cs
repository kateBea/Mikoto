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

/// <summary>A canvas to paint on. The paint stays in a texture, and Brush.slang adds to it.</summary>
public sealed class ShaderLabCanvas : Behaviour
{
    private static readonly string[] ColorNames = ["Red", "Yellow", "Green", "Blue", "White", "Black"];
    private static readonly Vector3[] Colors = [new(0.6f, 0.04f, 0.03f), new(0.85f, 0.5f, 0.04f), new(0.05f, 0.35f, 0.08f), new(0.03f, 0.12f, 0.5f), new(0.85f, 0.84f, 0.8f), new(0.015f, 0.015f, 0.02f)];

    public ComputeShader Brush = null!;
    public ShaderMaterial Look = null!;

    public int Width = 1280;
    public int Height = 800;

    [Tooltip("Of the canvas, in meters.")]
    public Vector2 Size = new(8f, 5f);

    private RenderTexture _paint = null!;
    private ShaderLabBoard _board = null!;
    private Transform _visitor = null!;
    private Vector2? _last;
    private int _color;
    private float _radius = 24f;

    private void Start()
    {
        _visitor = Actor.Find("Camera")!.Transform!;
        _paint = RenderTexture.Create(Width, Height, GraphicsFormat.RGBA16Float);
        _board = new ShaderLabBoard(Transform, Size, new Vector2(Width, Height));
        Clear();

        Demo.AddKey("Left mouse", "Paint, or throw cells in");
        Demo.AddControls(panel =>
        {
            panel.Choice("Paint", ColorNames, () => _color, value => _color = value);
            panel.Slider("Brush", 4f, 80f, "", () => _radius, value => _radius = value, 1f);
            panel.Button("New canvas", Clear);
        });
    }

    private void Update()
    {
        Vector2? place = _board.FindPixel(_visitor);

        if (place is { } to && Input.IsPointerOver && Input.GetMouseButton(MouseButton.Left))
        {
            Brush.Set("canvas", _paint);
            Brush.Set("from", _last ?? to);
            Brush.Set("to", to);
            Brush.Set("color", Colors[_color]);
            Brush.Set("radius", _radius);
            Brush.Dispatch("Paint", Width, Height);
            _last = to;
        }
        else
        {
            _last = null;
        }

        Look.Set("picture", _paint);
        Look.Set("color", Colors[_color]);
        Look.Set("brush", place is { } ring ? new Vector3(ring.X, ring.Y, _radius) : Vector3.Zero);
        _board.Draw(Look);
    }

    private void OnDestroy() => _paint?.Dispose();

    private void Clear()
    {
        Brush.Set("canvas", _paint);
        Brush.Dispatch("Clear", Width, Height);
    }
}
