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


using Mikoto.Hosting;

namespace Mikoto;

/// <summary>Where in a view's frame a pass runs.</summary>
public enum ViewStage
{
    /// <summary>Depth and normals exist, the picture doesn't yet.</summary>
    BeforeLighting,

    /// <summary>The lit scene, in light before tone mapping.</summary>
    AfterTransparency,

    /// <summary>The same, after lens blur and temporal anti-aliasing.</summary>
    AfterDepthOfField,

    /// <summary>Display colors, below the interface.</summary>
    AfterToneMapping,
}

/// <summary>What a pass can use; the order is the engine's ( UserPassResource ).</summary>
internal enum PassResourceKind
{
    Color,
    Depth,
    Normals,
    Motion,
    Scene,
    Texture,
    Buffer,
}

/// <summary>How a task uses a resource; the order is the engine's ( UserPassAccess ).</summary>
internal enum PassAccess
{
    Read,
    Write,
    Target,
    Depth,
}

/// <summary>A texture or buffer of a pass, or one of its view.</summary>
public readonly struct PassResource : IEquatable<PassResource>
{
    internal PassResource(PassResourceKind kind, int index = 0)
    {
        Kind = kind;
        Index = index;
    }

    internal PassResourceKind Kind { get; }

    internal int Index { get; }

    public bool Equals(PassResource other) => Kind == other.Kind && Index == other.Index;

    public override bool Equals(object? value) => value is PassResource other && Equals(other);

    public override int GetHashCode() => HashCode.Combine(Kind, Index);
}

/// <summary>The size of a view, or a part of it: view.Size / 2 is half its width and height, whatever size it gets.</summary>
public readonly struct ViewSize
{
    internal ViewSize(float scale)
    {
        Scale = scale;
    }

    internal float Scale { get; }

    public static ViewSize operator /(ViewSize size, float divisor) => new(size.Scale / divisor);

    public static ViewSize operator *(ViewSize size, float factor) => new(size.Scale * factor);
}

/// <summary>A view of the scene: the game's, or the editor's.</summary>
public sealed class View
{
    private View()
    {
    }

    /// <summary>Every view that shows the scene.</summary>
    public static View Main { get; } = new();

    /// <summary>Its size, for textures that follow it.</summary>
    public ViewSize Size => new(1f);

    /// <summary>The picture so far. Passes draw into it.</summary>
    public PassResource Color => new(PassResourceKind.Color);

    /// <summary>The depth of the scene. A shader reads it with SampleDepth, or as a Texture.</summary>
    public PassResource Depth => new(PassResourceKind.Depth);

    /// <summary>The directions of the surfaces.</summary>
    public PassResource Normals => new(PassResourceKind.Normals);

    /// <summary>How each pixel moved since the last frame. Only with temporal anti-aliasing.</summary>
    public PassResource Motion => new(PassResourceKind.Motion);

    /// <summary>The scene for rays, a RayScene in the shader. Only where Graphics.SupportsRays.</summary>
    public PassResource Scene => new(PassResourceKind.Scene);

    /// <summary>Puts the pass into the frame. It calls Register once, at once.</summary>
    public void AddPass(RenderPass pass, ViewStage stage) => RenderSchedule.Current.Add(pass, stage);

    /// <summary>Takes the pass out of the frame.</summary>
    public void RemovePass(RenderPass pass) => RenderSchedule.Current.Remove(pass);
}

/// <summary>A project's own pass: textures, buffers and tasks, declared once and run in every frame.</summary>
public abstract class RenderPass
{
    /// <summary>Declares what the pass uses and does.</summary>
    /// <param name="graph">Takes the declarations.</param>
    /// <param name="view">The view it runs in: size, color, depth.</param>
    public abstract void Register(FrameGraph graph, View view);
}

/// <summary>Takes a pass's declarations.</summary>
public sealed class FrameGraph
{
    internal FrameGraph(PassRecord record)
    {
        Record = record;
    }

    internal PassRecord Record { get; }

    internal List<Action> Recorders { get; } = [];

    /// <summary>A texture that lasts for the frame, sized after the view.</summary>
    public PassResource CreateTexture(string name, ViewSize size, GraphicsFormat format) =>
        new(PassResourceKind.Texture, Record.AddTexture(name, 0, 0, size.Scale, format));

    /// <summary>A texture that lasts for the frame.</summary>
    public PassResource CreateTexture(string name, int width, int height, GraphicsFormat format) =>
        new(PassResourceKind.Texture, Record.AddTexture(name, width, height, 1f, format));

    /// <summary>A buffer that lasts for the frame.</summary>
    /// <typeparam name="T">The shader's element.</typeparam>
    public PassResource CreateBuffer<T>(string name, int count) where T : unmanaged =>
        new(PassResourceKind.Buffer, Record.AddBuffer(name, count, System.Runtime.CompilerServices.Unsafe.SizeOf<T>()));

    /// <summary>Adds a step. Steps run in this order, as far as they depend on each other.</summary>
    public void AddTask(PassTask task) => task.Declare(this);
}

/// <summary>A step of a pass, with everything it touches declared, so that the engine can order it and wait where it has to.</summary>
public sealed class PassTask
{
    private readonly string _name;
    private readonly bool _draws;
    private readonly List<Action<PassRecord, int>> _uses = [];
    private Action<TaskContext>? _execute;

    private PassTask(string name, bool draws)
    {
        _name = name;
        _draws = draws;
    }

    /// <summary>A step that dispatches compute shaders.</summary>
    public static PassTask Compute(string name) => new(name, draws: false);

    /// <summary>A step that draws.</summary>
    public static PassTask Raster(string name) => new(name, draws: true);

    /// <summary>Its shaders read this.</summary>
    public PassTask Reads(PassResource resource) => Use(PassAccess.Read, resource);

    /// <summary>Its shaders read this.</summary>
    public PassTask Reads(GraphicsBuffer buffer) => Use((record, task) => record.AddBufferUse(task, (int)PassAccess.Read, buffer));

    /// <summary>Its shaders read this.</summary>
    public PassTask Reads(RenderTexture texture) => Use((record, task) => record.AddTextureUse(task, (int)PassAccess.Read, texture));

    /// <summary>Its shaders write this, and may read it too.</summary>
    public PassTask Writes(PassResource resource) => Use(PassAccess.Write, resource);

    /// <summary>Its shaders write this, and may read it too.</summary>
    public PassTask Writes(GraphicsBuffer buffer) => Use((record, task) => record.AddBufferUse(task, (int)PassAccess.Write, buffer));

    /// <summary>Its shaders write this, and may read it too.</summary>
    public PassTask Writes(RenderTexture texture) => Use((record, task) => record.AddTextureUse(task, (int)PassAccess.Write, texture));

    /// <summary>It draws into this.</summary>
    public PassTask ColorAttachment(PassResource resource) => Use(PassAccess.Target, resource);

    /// <summary>It draws into this.</summary>
    public PassTask ColorAttachment(RenderTexture texture) => Use((record, task) => record.AddTextureUse(task, (int)PassAccess.Target, texture));

    /// <summary>What it draws is hidden behind what is nearer in this.</summary>
    public PassTask DepthAttachment(PassResource resource) => Use(PassAccess.Depth, resource);

    /// <summary>What to do, called with every update of the game, after the scripts.</summary>
    public PassTask Executes(Action<TaskContext> execute)
    {
        _execute = execute;
        return this;
    }

    internal void Declare(FrameGraph graph)
    {
        var record = graph.Record;
        var index = record.AddTask(_name, _draws);

        foreach (var use in _uses)
        {
            use(record, index);
        }

        if (_execute is not { } execute)
        {
            throw new InvalidOperationException($"The task '{_name}' does nothing: give it Executes.");
        }

        var context = new TaskContext(record, index);

        graph.Recorders.Add(() =>
        {
            record.Clear(index);
            execute(context);
        });
    }

    private PassTask Use(PassAccess access, PassResource resource) =>
        Use((record, task) => record.AddUse(task, (int)access, (int)resource.Kind, resource.Index));

    private PassTask Use(Action<PassRecord, int> use)
    {
        _uses.Add(use);
        return this;
    }
}

/// <summary>What a task can do. The parameters of a shader are those it has at the call.</summary>
public sealed class TaskContext
{
    private readonly PassRecord _record;
    private readonly int _task;

    internal TaskContext(PassRecord record, int task)
    {
        _record = record;
        _task = task;
    }

    /// <summary>Runs an entry point with this many threads.</summary>
    public void Dispatch(ComputeShader shader, string entryPoint, int threadsX, int threadsY = 1, int threadsZ = 1) =>
        _record.Dispatch(_task, shader, entryPoint, threadsX, threadsY, threadsZ);

    /// <summary>Runs an entry point with a thread for each pixel of a texture.</summary>
    public void DispatchPixels(ComputeShader shader, string entryPoint, PassResource texture) =>
        _record.DispatchPixels(_task, shader, entryPoint, (int)texture.Kind, texture.Index);

    /// <summary>Draws without a mesh: the vertex shader makes the corners from their number.</summary>
    public void Draw(ShaderMaterial material, int vertices, int instances = 1) => _record.Draw(_task, material, vertices, instances);

    /// <summary>Draws over the whole picture. The vertex shader returns GetFullScreenVertex.</summary>
    public void DrawFullScreen(ShaderMaterial material) => Draw(material, vertices: 3);
}

/// <summary>A world's passes, and its buffers on their way back from the graphics card.</summary>
internal sealed class RenderSchedule
{
    private static readonly Dictionary<ulong, RenderSchedule> Worlds = [];

    private readonly List<(RenderPass Pass, FrameGraph Graph)> _passes = [];
    private readonly List<(GraphicsReadback Readback, Action<byte[]> Read)> _reads = [];

    /// <summary>The schedule of the world whose scripts run.</summary>
    internal static RenderSchedule Current
    {
        get
        {
            var world = CoroutineScheduler.CurrentWorld;

            if (!Worlds.TryGetValue(world, out var schedule))
            {
                schedule = new RenderSchedule();
                Worlds.Add(world, schedule);
            }

            return schedule;
        }
    }

    internal static void EndWorld(ulong world) => Worlds.Remove(world);

    /// <summary>After the scripts of an update: hands out the buffers that arrived and records the passes.</summary>
    internal static void Tick(ulong world, Action<string, Exception> report)
    {
        if (Worlds.TryGetValue(world, out var schedule))
        {
            schedule.FinishReads(report);
            schedule.RecordPasses(report);
        }
    }

    internal void AddRead(GraphicsReadback readback, Action<byte[]> read) => _reads.Add((readback, read));

    internal void Add(RenderPass pass, ViewStage stage)
    {
        Remove(pass);

        var graph = new FrameGraph(PassRecord.Create(pass.GetType().Name));

        try
        {
            pass.Register(graph, View.Main);
            graph.Record.Start((int)stage);
        }
        catch
        {
            graph.Record.Dispose();
            throw;
        }

        _passes.Add((pass, graph));
    }

    internal void Remove(RenderPass pass)
    {
        var index = _passes.FindIndex(entry => ReferenceEquals(entry.Pass, pass));

        if (index >= 0)
        {
            _passes[index].Graph.Record.Dispose();
            _passes.RemoveAt(index);
        }
    }

    private void FinishReads(Action<string, Exception> report)
    {
        // A callback may ask for the next read.
        for (var index = 0; index < _reads.Count;)
        {
            var (readback, read) = _reads[index];

            if (!readback.IsDone)
            {
                ++index;
                continue;
            }

            _reads.RemoveAt(index);

            try
            {
                using (readback)
                {
                    read(readback.GetData());
                }
            }
            catch (Exception exception)
            {
                report("ReadAsync", exception);
            }
        }
    }

    private void RecordPasses(Action<string, Exception> report)
    {
        foreach (var (pass, graph) in _passes.ToArray())
        {
            try
            {
                foreach (var record in graph.Recorders)
                {
                    record();
                }
            }
            catch (Exception exception)
            {
                // It would fail in every frame.
                Remove(pass);
                report($"{pass.GetType().Name} was taken out of the frame", exception);
            }
        }
    }
}
