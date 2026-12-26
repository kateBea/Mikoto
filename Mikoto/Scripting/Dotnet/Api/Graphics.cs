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


using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Mikoto;

/// <summary>Something on the graphics card that a script made. Dispose lets go of it; when Play ends all of them go.</summary>
public abstract class GraphicsResource : IDisposable
{
    private protected GraphicsResource(ulong handle)
    {
        Handle = handle;
    }

    internal ulong Handle { get; private set; }

    /// <summary>Lets go of it. What the graphics card still does with it is finished first.</summary>
    public void Dispose()
    {
        if (Handle != 0)
        {
            Graphics.Release(Handle);
            Handle = 0;
        }
    }
}

/// <summary>A GraphicsBuffer of structs. The struct has the fields of the shader's struct, in the same order.</summary>
/// <typeparam name="T">A struct of numbers and vectors. A bool in it doesn't match a shader's; use uint.</typeparam>
public sealed class GraphicsBuffer<T> : IDisposable where T : unmanaged
{
    private readonly GraphicsBuffer _buffer;

    /// <summary>A buffer of count elements, all zero.</summary>
    public GraphicsBuffer(int count)
    {
        _buffer = GraphicsBuffer.Create(count, Unsafe.SizeOf<T>());
    }

    /// <summary>A buffer that holds the elements.</summary>
    public GraphicsBuffer(ReadOnlySpan<T> elements) : this(elements.Length)
    {
        SetData(elements);
    }

    /// <summary>How many elements there are.</summary>
    public int Count => _buffer.Count;

    /// <summary>Writes elements from first on. Dispatches called before it still see the old ones.</summary>
    public void SetData(ReadOnlySpan<T> elements, int first = 0) => _buffer.SetData(MemoryMarshal.AsBytes(elements), first);

    /// <summary>Calls back with the elements as they are after the dispatches called so far: a few frames later, on the
    /// scripts' thread, without the game waiting for the graphics card.</summary>
    public void ReadAsync(Action<T[]> read) => _buffer.ReadAsync(bytes => read(MemoryMarshal.Cast<byte, T>(bytes).ToArray()));

    /// <summary>Lets go of the buffer.</summary>
    public void Dispose() => _buffer.Dispose();

    /// <summary>The buffer without its type, as shaders take it.</summary>
    public static implicit operator GraphicsBuffer(GraphicsBuffer<T> buffer) => buffer._buffer;
}

public sealed partial class GraphicsBuffer
{
    /// <summary>Calls back with the bytes as they are after the dispatches called so far, a few frames later.</summary>
    public void ReadAsync(Action<byte[]> read) => RenderSchedule.Current.AddRead(RequestRead(), read);
}

public sealed partial class ComputeShader
{
    /// <summary>Sets a number of the shader.</summary>
    public void Set(string name, float value) => SetNumber(name, value);

    /// <summary>Sets a whole number of the shader.</summary>
    public void Set(string name, int value) => SetNumber(name, value);

    /// <summary>Sets a whole number of the shader.</summary>
    public void Set(string name, uint value) => SetNumber(name, value);

    /// <summary>Sets a uint of the shader to 0 or 1.</summary>
    public void Set(string name, bool value) => SetNumber(name, value ? 1 : 0);

    /// <summary>Sets a float2.</summary>
    public void Set(string name, Vector2 value) => SetVector(name, new Vector4(value.X, value.Y, 0f, 0f));

    /// <summary>Sets a float3.</summary>
    public void Set(string name, Vector3 value) => SetVector(name, new Vector4(value.X, value.Y, value.Z, 0f));

    /// <summary>Sets a float4.</summary>
    public void Set(string name, Vector4 value) => SetVector(name, value);

    /// <summary>Sets a float3 or float4 to a color.</summary>
    public void Set(string name, Color value) => SetVector(name, new Vector4(value.R, value.G, value.B, value.A));

    /// <summary>Sets a float4x4.</summary>
    public void Set(string name, in System.Numerics.Matrix4x4 value) => SetMatrix(name, MemoryMarshal.AsBytes(new ReadOnlySpan<System.Numerics.Matrix4x4>(in value)));

    /// <summary>Gives the shader a buffer.</summary>
    public void Set(string name, GraphicsBuffer value) => SetBuffer(name, value);

    /// <summary>Gives the shader a texture that shaders write.</summary>
    public void Set(string name, RenderTexture value) => SetRenderTexture(name, value);

    /// <summary>Gives the shader an image of the project. It reads zeros until the image is loaded.</summary>
    public void Set(string name, Texture? value) => SetTexture(name, value?.Path ?? "");

    /// <summary>Gives the shader something of a RenderPass or of its view.</summary>
    public void Set(string name, PassResource value) => PassRecord.SetComputeResource(this, name, (int)value.Kind, value.Index);
}

public sealed partial class ShaderMaterial
{
    /// <summary>Sets a number of the shader.</summary>
    public void Set(string name, float value) => SetNumber(name, value);

    /// <summary>Sets a whole number of the shader.</summary>
    public void Set(string name, int value) => SetNumber(name, value);

    /// <summary>Sets a whole number of the shader.</summary>
    public void Set(string name, uint value) => SetNumber(name, value);

    /// <summary>Sets a uint of the shader to 0 or 1.</summary>
    public void Set(string name, bool value) => SetNumber(name, value ? 1 : 0);

    /// <summary>Sets a float2.</summary>
    public void Set(string name, Vector2 value) => SetVector(name, new Vector4(value.X, value.Y, 0f, 0f));

    /// <summary>Sets a float3.</summary>
    public void Set(string name, Vector3 value) => SetVector(name, new Vector4(value.X, value.Y, value.Z, 0f));

    /// <summary>Sets a float4.</summary>
    public void Set(string name, Vector4 value) => SetVector(name, value);

    /// <summary>Sets a float3 or float4 to a color.</summary>
    public void Set(string name, Color value) => SetVector(name, new Vector4(value.R, value.G, value.B, value.A));

    /// <summary>Sets a float4x4.</summary>
    public void Set(string name, in System.Numerics.Matrix4x4 value) => SetMatrix(name, MemoryMarshal.AsBytes(new ReadOnlySpan<System.Numerics.Matrix4x4>(in value)));

    /// <summary>Gives the shader a buffer.</summary>
    public void Set(string name, GraphicsBuffer value) => SetBuffer(name, value);

    /// <summary>Gives the shader a texture that shaders write.</summary>
    public void Set(string name, RenderTexture value) => SetRenderTexture(name, value);

    /// <summary>Gives the shader an image of the project. It reads zeros until the image is loaded.</summary>
    public void Set(string name, Texture? value) => SetTexture(name, value?.Path ?? "");

    /// <summary>Gives the shader something of a RenderPass or of its view.</summary>
    public void Set(string name, PassResource value) => PassRecord.SetMaterialResource(this, name, (int)value.Kind, value.Index);
}

public static partial class Graphics
{
    /// <summary>Draws a model with a shader of the project.</summary>
    public static void DrawMesh(ShaderMaterial material, Model model, Vector3 position, Quaternion rotation, Vector3 scale, int instances = 1) =>
        DrawMesh(material, model.Path, position, rotation, scale, instances);
}
