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


using System.Reflection;
using System.Text.Json;

namespace Mikoto.Hosting;

/// <summary>What a saved field holds ( BehaviourFieldType in BehaviourSchema.hh, same names ).</summary>
internal enum FieldKind
{
    Bool,
    Int,
    Float,
    String,
    Vector2,
    Vector3,
    Vector4,
    Quaternion,
    Color,
    Enum,
    Actor,
    Component,
    Asset,
    ScriptableAsset,
}

/// <summary>A field type the engine can save: its kind, element type, whether it is a list, and what it refers to.</summary>
internal sealed record FieldShape(FieldKind Kind, Type Element, bool List, string Reference);

/// <summary>Resolves references to components once every behaviour of the frame exists.</summary>
/// <remarks>
/// Unity links references after loading the whole scene. Here a behaviour's component
/// references are set before its first message, when the behaviours they point to have been created.
/// </remarks>
internal sealed class FieldReader(ulong world)
{
    internal ulong World { get; } = world;
    internal List<Action> Pending { get; } = new();
}

/// <summary>Reads and writes saved fields in the form BehaviourSchema.hh describes.</summary>
internal static class FieldCodec
{
    /// <summary>The shape of a field type, or null when the engine cannot save it.</summary>
    internal static FieldShape? Shape(Type type)
    {
        if (type.IsArray && type.GetArrayRank() == 1)
        {
            return ElementShape(type.GetElementType()!, list: true);
        }

        if (type.IsGenericType && type.GetGenericTypeDefinition() == typeof(List<>))
        {
            return ElementShape(type.GetGenericArguments()[0], list: true);
        }

        return ElementShape(type, list: false);
    }

    private static FieldShape? ElementShape(Type type, bool list)
    {
        FieldShape Make(FieldKind kind, string reference = "") => new(kind, type, list, reference);

        return type switch
        {
            _ when type == typeof(bool) => Make(FieldKind.Bool),
            _ when type == typeof(int) || type == typeof(uint) || type == typeof(long) || type == typeof(short) || type == typeof(byte) => Make(FieldKind.Int),
            _ when type == typeof(float) || type == typeof(double) => Make(FieldKind.Float),
            _ when type == typeof(string) => Make(FieldKind.String),
            _ when type == typeof(Vector2) => Make(FieldKind.Vector2),
            _ when type == typeof(Vector3) => Make(FieldKind.Vector3),
            _ when type == typeof(Vector4) => Make(FieldKind.Vector4),
            _ when type == typeof(Quaternion) => Make(FieldKind.Quaternion),
            _ when type == typeof(Color) => Make(FieldKind.Color),
            _ when type.IsEnum => Make(FieldKind.Enum, type.Name),
            _ when type == typeof(Actor) => Make(FieldKind.Actor),
            _ when typeof(Component).IsAssignableFrom(type) && type != typeof(Component) => Make(FieldKind.Component, ComponentName(type)),
            _ when Asset.GetKind(type) is { } kind => Make(FieldKind.Asset, kind),
            _ when typeof(ScriptableAsset).IsAssignableFrom(type) && type != typeof(ScriptableAsset) => Make(FieldKind.ScriptableAsset, type.FullName ?? type.Name),
            _ => null,
        };
    }

    // Engine components by their ComponentType name, behaviours by their full class name.
    internal static string ComponentName(Type type) =>
        ComponentTypes.TryGet(type, out var kind, out _) ? kind.ToString() : type.FullName ?? type.Name;

    /// <summary>A saved value as fieldType ( an array or List for lists ); null keeps the field's current value.</summary>
    /// <param name="assign">Sets the field later, for component references ( see FieldReader ).</param>
    internal static object? Read(JsonElement value, FieldShape shape, Type fieldType, FieldReader reader, Action<object?> assign)
    {
        if (!shape.List)
        {
            return ReadElement(value, shape, reader, assign);
        }

        if (value.ValueKind != JsonValueKind.Array)
        {
            return null;
        }

        // Elements start at their type's default; a component reference fills its slot later.
        System.Collections.IList elements = fieldType.IsArray
            ? Array.CreateInstance(shape.Element, value.GetArrayLength())
            : (System.Collections.IList)Activator.CreateInstance(fieldType)!;
        var empty = shape.Element.IsValueType ? Activator.CreateInstance(shape.Element) : null;
        var index = 0;

        foreach (var element in value.EnumerateArray())
        {
            var position = index++;
            var read = ReadElement(element, shape, reader, late => elements[position] = late) ?? empty;

            if (fieldType.IsArray)
            {
                elements[position] = read;
            }
            else
            {
                elements.Add(read);
            }
        }

        return elements;
    }

    private static object? ReadElement(JsonElement value, FieldShape shape, FieldReader reader, Action<object?> assign)
    {
        try
        {
            var type = shape.Element;

            switch (shape.Kind)
            {
                case FieldKind.Bool: return value.GetBoolean();
                case FieldKind.Int: return Convert.ChangeType(value.GetInt64(), type);
                case FieldKind.Float: return Convert.ChangeType(value.GetDouble(), type);
                case FieldKind.String: return value.GetString();
                case FieldKind.Vector2: return new Vector2(Number(value, 0), Number(value, 1));
                case FieldKind.Vector3: return new Vector3(Number(value, 0), Number(value, 1), Number(value, 2));
                case FieldKind.Vector4: return new Vector4(Number(value, 0), Number(value, 1), Number(value, 2), Number(value, 3));
                case FieldKind.Quaternion: return new Quaternion(Number(value, 0), Number(value, 1), Number(value, 2), Number(value, 3));
                case FieldKind.Color: return new Color(Number(value, 0), Number(value, 1), Number(value, 2), Number(value, 3));
                case FieldKind.Enum:
                    return value.ValueKind == JsonValueKind.String ? Enum.Parse(type, value.GetString()!) : Enum.ToObject(type, value.GetInt64());
                case FieldKind.Actor:
                    return Actor.Wrap(new ActorRef(reader.World, value.GetUInt64()));
                case FieldKind.Component:
                {
                    var actor = Actor.Wrap(new ActorRef(reader.World, value.GetUInt64()));

                    if (actor != null)
                    {
                        reader.Pending.Add(() => assign(actor.GetComponent(type)));
                    }

                    return null;
                }
                case FieldKind.Asset: return Asset.Create(type, value.GetString() ?? "");
                case FieldKind.ScriptableAsset:
                {
                    var asset = BehaviourHost.LoadAsset(reader.World, value.GetString() ?? "");
                    return type.IsInstanceOfType(asset) ? asset : null;
                }
                default: return null;
            }
        }
        catch (Exception exception) when (exception is InvalidOperationException or FormatException or ArgumentException or IndexOutOfRangeException or OverflowException or InvalidCastException or ScriptApiException)
        {
            // A value that no longer fits its field keeps the default.
            return null;
        }
    }

    // A vector saved with fewer components than its type reads the missing ones as zero.
    private static float Number(JsonElement array, int index) =>
        index < array.GetArrayLength() ? array[index].GetSingle() : 0.0f;

    /// <summary>Writes a value in the saved form ( class defaults for the editor ).</summary>
    internal static void Write(Utf8JsonWriter writer, object? value, FieldShape shape)
    {
        if (!shape.List)
        {
            WriteElement(writer, value, shape);
            return;
        }

        writer.WriteStartArray();

        if (value is System.Collections.IEnumerable elements)
        {
            foreach (var element in elements)
            {
                WriteElement(writer, element, shape);
            }
        }

        writer.WriteEndArray();
    }

    private static void WriteElement(Utf8JsonWriter writer, object? value, FieldShape shape)
    {
        switch (value)
        {
            case null when shape.Kind is FieldKind.Actor or FieldKind.Component:
                writer.WriteNumberValue(0);
                return;
            case null when shape.Kind is FieldKind.Asset or FieldKind.ScriptableAsset or FieldKind.String:
                writer.WriteStringValue("");
                return;
            case null:
                writer.WriteNullValue();
                return;
            case bool flag:
                writer.WriteBooleanValue(flag);
                return;
            case string text:
                writer.WriteStringValue(text);
                return;
            case Enum:
                writer.WriteStringValue(value.ToString());
                return;
            case Vector2 v:
                WriteNumbers(writer, v.X, v.Y);
                return;
            case Vector3 v:
                WriteNumbers(writer, v.X, v.Y, v.Z);
                return;
            case Vector4 v:
                WriteNumbers(writer, v.X, v.Y, v.Z, v.W);
                return;
            case Quaternion q:
                WriteNumbers(writer, q.X, q.Y, q.Z, q.W);
                return;
            case Color c:
                WriteNumbers(writer, c.R, c.G, c.B, c.A);
                return;
            case Object reference:
                writer.WriteNumberValue(reference.Reference.Actor);
                return;
            case Asset asset:
                writer.WriteStringValue(asset.Path);
                return;
            case ComputeShader shader:
                writer.WriteStringValue(shader.Path);
                return;
            case ShaderMaterial material:
                writer.WriteStringValue(material.Path);
                return;
            case ScriptableAsset asset:
                writer.WriteStringValue(asset.Path);
                return;
            case float or double:
                writer.WriteNumberValue(Convert.ToDouble(value));
                return;
            default:
                writer.WriteNumberValue(Convert.ToInt64(value));
                return;
        }
    }

    private static void WriteNumbers(Utf8JsonWriter writer, params float[] numbers)
    {
        writer.WriteStartArray();

        foreach (var number in numbers)
        {
            writer.WriteNumberValue(number);
        }

        writer.WriteEndArray();
    }
}
