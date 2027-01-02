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

/// <summary>Draws a toy over the whole view, in display colors, so that it looks the same as on ShaderToy.</summary>
public sealed class ToyPass(ShaderMaterial image, RenderTexture[] kept) : RenderPass
{
    public override void Register(FrameGraph graph, View view)
    {
        PassTask task = PassTask.Raster("ShaderToy").ColorAttachment(view.Color);

        foreach (RenderTexture texture in kept)
        {
            task.Reads(texture);
        }

        graph.AddTask(task.Executes(context => context.DrawFullScreen(image)));
    }
}

/// <summary>
/// A playground like ShaderToy: one shader at a time fills the view, and this script tells it the time, the mouse and what its
/// buffer held. The arrow keys go to the next one, R starts it again, and Space stops the time.
/// </summary>
public sealed class ShaderToy : Behaviour
{
    private const string Folder = "Assets/Shaders/";
    private const string Extension = ".slang";
    private const string BufferEnding = "Buffer";

    // Names instead of the shaders themselves, which would all be compiled when the scene starts.
    [Tooltip("The names of files in Assets/Shaders with a mainImage, in the order of the arrow keys.")]
    public string[] Toys = [];

    [Tooltip("Those of them that have a buffer. The one of Ink.slang is InkBuffer.slang.")]
    public string[] WithBuffer = [];

    [Min(16f)]
    [Tooltip("Of a toy's buffer, in pixels. It is as wide as the view is for its height.")]
    public int BufferHeight = 720;

    [Header("Images for iChannel1 to iChannel3")]
    public Texture? Channel1;
    public Texture? Channel2;
    public Texture? Channel3;

    private Camera _camera = null!;
    private string[] _toys = [];
    private ShaderMaterial _image = null!;
    private ComputeShader? _buffer;
    private ToyPass? _pass;

    // The buffer's last frame, and the one that is being made.
    private RenderTexture[] _kept = [];

    private int _index;
    private bool _isPaused;
    private float _time;
    private int _frame;

    // As iMouse has it, but from 0 to 1.
    private Vector2 _mouse;
    private Vector2 _pressed;
    private Vector2 _dragged;
    private bool _isDown;
    private bool _wasPressed;

    private void Start()
    {
        _camera = GetComponent<Camera>()!;

        // Buffers are compute shaders, which Direct3D 11 and OpenGL don't run.
        _toys = [.. Toys.Where(toy => Graphics.SupportsCompute || !HasBuffer(toy))];

        if (_toys.Length == 0)
        {
            Debug.LogWarning("There is no toy to show.");
            Enabled = false;
            return;
        }

        Show(0);
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.RightArrow))
        {
            Show(_index + 1);
        }

        if (Input.GetKeyDown(Key.LeftArrow))
        {
            Show(_index - 1);
        }

        if (Input.GetKeyDown(Key.R))
        {
            Show(_index);
        }

        if (Input.GetKeyDown(Key.Space))
        {
            _isPaused = !_isPaused;
        }

        FollowMouse();

        if (!_isPaused)
        {
            FillBuffer();
        }

        Give(_image.Set);

        if (_kept.Length != 0)
        {
            _image.Set("channel0", _kept[0]);
        }

        if (_pass is null)
        {
            Graphics.DrawProcedural(_image, vertices: 3);
        }

        if (!_isPaused)
        {
            _time += Time.DeltaTime;
            ++_frame;
        }
    }

    private void OnDestroy() => Clear();

    /// <summary>Starts a toy from the beginning.</summary>
    private void Show(int index)
    {
        Clear();

        _index = (index + _toys.Length) % _toys.Length;
        (_image, _buffer) = Load(_index);

        // The ones beside it are compiled meanwhile, so that the arrow keys needn't wait for them.
        Load(_index + 1);
        Load(_index - 1);

        _time = 0f;
        _frame = 0;
        _mouse = _pressed = _dragged = Vector2.Zero;
        _isDown = false;

        SetImages(_image.Set);

        if (_buffer is not null)
        {
            SetImages(_buffer.Set);
        }

        Prepare();
        Debug.Log($"{_index + 1} of {_toys.Length}: {_toys[_index]}");
    }

    private void Prepare()
    {
        if (_buffer is not null)
        {
            int width = GetBufferWidth();
            _kept = [RenderTexture.Create(width, BufferHeight), RenderTexture.Create(width, BufferHeight)];
        }

        // Without passes, the toy is drawn into the scene, and tone mapping changes its colors.
        if (Graphics.SupportsCompute)
        {
            _pass = new ToyPass(_image, _kept);
            View.Main.AddPass(_pass, ViewStage.AfterToneMapping);
        }
    }

    private void Clear()
    {
        if (_pass is not null)
        {
            View.Main.RemovePass(_pass);
            _pass = null;
        }

        foreach (RenderTexture texture in _kept)
        {
            texture.Dispose();
        }

        _kept = [];
    }

    private (ShaderMaterial Image, ComputeShader? Buffer) Load(int index)
    {
        string toy = _toys[(index + _toys.Length) % _toys.Length];
        ComputeShader? buffer = HasBuffer(toy) ? ComputeShader.Load($"{Folder}{toy}{BufferEnding}{Extension}") : null;
        return (ShaderMaterial.Load($"{Folder}{toy}{Extension}"), buffer);
    }

    private bool HasBuffer(string toy) => WithBuffer.Contains(toy);

    private void FillBuffer()
    {
        if (_buffer is null)
        {
            return;
        }

        // The view has another shape now, so the buffer starts again with it.
        if (_kept[0].Width != GetBufferWidth())
        {
            Clear();
            Prepare();
        }

        Give(_buffer.Set);
        _buffer.Set("channel0", _kept[0]);
        _buffer.Set("size", new Vector2(_kept[0].Width, _kept[0].Height));
        _buffer.Set("result", _kept[1]);
        _buffer.Dispatch("FillBuffer", _kept[0].Width, _kept[0].Height);
        (_kept[0], _kept[1]) = (_kept[1], _kept[0]);
    }

    // The camera is orthographic, so its rays start as far apart as its picture is wide and high.
    private int GetBufferWidth()
    {
        float width = GetDistance(new Vector2(0f, 0.5f), new Vector2(1f, 0.5f));
        float height = GetDistance(new Vector2(0.5f, 0f), new Vector2(0.5f, 1f));
        return Math.Max((int)MathF.Round(BufferHeight * width / height), 1);
    }

    private float GetDistance(Vector2 from, Vector2 to) =>
        Vector3.Distance(_camera.ViewportPointToRay(from).Origin, _camera.ViewportPointToRay(to).Origin);

    // ShaderToy's iMouse keeps the last place after the button is let go, and counts from the bottom.
    private void FollowMouse()
    {
        Vector2 pointer = Input.MouseViewportPosition;
        Vector2 place = new(pointer.X, 1f - pointer.Y);

        _wasPressed = Input.IsPointerOver && Input.GetMouseButtonDown(MouseButton.Left);
        _isDown = Input.GetMouseButton(MouseButton.Left) && (_isDown || _wasPressed);

        if (_wasPressed)
        {
            _pressed = _mouse = place;
        }

        if (_isDown)
        {
            // Up and down ends somewhere, so that the way back starts at once.
            _dragged += place - _mouse;
            _dragged.Y = Math.Clamp(_dragged.Y, -1f, 1f);
            _mouse = place;
        }
    }

    private void Give(Action<string, Vector4> set)
    {
        DateTime now = DateTime.Now;
        float delta = Time.DeltaTime;

        set("clock", new Vector4(_time, delta, _frame, delta > 0f ? 1f / delta : 0f));
        set("date", new Vector4(now.Year, now.Month - 1, now.Day, (float)now.TimeOfDay.TotalSeconds));
        set("drag", new Vector4(_dragged.X, _dragged.Y, 0f, 0f));
        set("mouse", new Vector4(_mouse.X, _mouse.Y, _isDown ? _pressed.X : -_pressed.X, _wasPressed ? _pressed.Y : -_pressed.Y));
    }

    // Once for each toy: setting an image loads it.
    private void SetImages(Action<string, Texture?> set)
    {
        set("channel1", Channel1);
        set("channel2", Channel2);
        set("channel3", Channel3);
    }
}
