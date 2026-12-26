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

/// <summary>Describes a class for the editor, in the JSON form BehaviourSchema.hh reads.</summary>
internal static class BehaviourSchemaWriter
{
    // The game framework's kinds by base class ( Game.cs ), as BehaviourSchema.hh names them.
    private static readonly (Type Base, string Kind)[] GameKinds =
    [
        (typeof(GameInstance), "GameInstance"),
        (typeof(GameInstanceSubsystem), "GameInstanceSubsystem"),
        (typeof(GameMode), "GameMode"),
        (typeof(GameState), "GameState"),
        (typeof(WorldSubsystem), "WorldSubsystem"),
    ];

    private static string KindOf(Type type)
    {
        foreach (var (baseType, kind) in GameKinds)
        {
            if (baseType.IsAssignableFrom(type))
            {
                return kind;
            }
        }

        return typeof(Behaviour).IsAssignableFrom(type) ? "Behaviour" : "ScriptableAsset";
    }

    internal static void Write(Utf8JsonWriter writer, BehaviourClass behaviourClass)
    {
        var type = behaviourClass.Type;
        var assetMenu = type.GetCustomAttribute<CreateAssetMenuAttribute>();

        writer.WriteStartObject();
        writer.WriteString("kind", KindOf(type));
        writer.WriteString("class", type.FullName ?? type.Name);

        if (behaviourClass.IsBehaviour)
        {
            writer.WriteString("menu", type.GetCustomAttribute<AddComponentMenuAttribute>()?.Menu ?? "");
        }
        else if (assetMenu != null)
        {
            writer.WriteString("menu", string.IsNullOrEmpty(assetMenu.MenuName) ? type.Name : assetMenu.MenuName);
            writer.WriteString("fileName", string.IsNullOrEmpty(assetMenu.FileName) ? $"New {type.Name}" : assetMenu.FileName);
        }

        writer.WriteStartArray("requires");

        foreach (var required in type.GetCustomAttributes<RequireComponentAttribute>(inherit: true).SelectMany(attribute => attribute.Types))
        {
            writer.WriteStringValue(FieldCodec.ComponentName(required));
        }

        writer.WriteEndArray();
        writer.WriteBoolean("disallowMultiple", type.IsDefined(typeof(DisallowMultipleComponentAttribute), inherit: true));

        var defaults = CreateDefaults(type);
        writer.WriteStartArray("fields");

        foreach (var field in behaviourClass.OrderedFields)
        {
            WriteField(writer, field, defaults);
        }

        writer.WriteEndArray();
        writer.WriteBoolean("predicts", typeof(IPredictedBehaviour).IsAssignableFrom(type));
        writer.WriteStartArray("calls");

        // By name, so every machine numbers them alike.
        foreach (var method in behaviourClass.NetworkCalls.OrderBy(method => method.Name, StringComparer.Ordinal))
        {
            var server = method.GetCustomAttribute<ServerCallAttribute>();
            writer.WriteStartObject();
            writer.WriteString("name", method.Name);
            writer.WriteBoolean("server", server != null);
            writer.WriteBoolean("requiresOwner", server?.RequiresOwner ?? false);
            writer.WriteBoolean("reliable", !(server?.Unreliable ?? method.GetCustomAttribute<ClientCallAttribute>()!.Unreliable));
            writer.WriteEndObject();
        }

        writer.WriteEndArray();
        writer.WriteEndObject();
    }

    // The field initializers' values; a class whose constructor fails shows empty defaults.
    private static object? CreateDefaults(Type type)
    {
        try
        {
            return Activator.CreateInstance(type, nonPublic: true);
        }
        catch (Exception exception) when (exception is TargetInvocationException or MissingMethodException or MemberAccessException)
        {
            return null;
        }
    }

    private static void WriteField(Utf8JsonWriter writer, SerializedField field, object? defaults)
    {
        var info = field.Info;
        var shape = field.Shape;

        writer.WriteStartObject();
        writer.WriteString("name", info.Name);
        writer.WriteString("type", shape.Kind.ToString());
        writer.WriteBoolean("list", shape.List);

        if (shape.Reference.Length > 0)
        {
            writer.WriteString("reference", shape.Reference);
        }

        if (shape.Kind == FieldKind.Enum)
        {
            writer.WriteStartArray("enum");

            foreach (var name in Enum.GetNames(shape.Element))
            {
                writer.WriteStringValue(name);
            }

            writer.WriteEndArray();
        }

        writer.WritePropertyName("default");
        FieldCodec.Write(writer, defaults == null ? null : info.GetValue(defaults), shape);

        if (info.GetCustomAttribute<HeaderAttribute>() is { } header)
        {
            writer.WriteString("header", header.Header);
        }

        if (info.GetCustomAttribute<TooltipAttribute>() is { } tooltip)
        {
            writer.WriteString("tooltip", tooltip.Tooltip);
        }

        if (info.GetCustomAttribute<RangeAttribute>() is { } range)
        {
            writer.WriteNumber("min", range.Min);
            writer.WriteNumber("max", range.Max);
        }
        else if (info.GetCustomAttribute<MinAttribute>() is { } minimum)
        {
            writer.WriteNumber("min", minimum.Min);
        }

        if (info.GetCustomAttribute<MultilineAttribute>() is { } multiline)
        {
            writer.WriteNumber("lines", multiline.Lines);
        }

        writer.WriteBoolean("hidden", info.IsDefined(typeof(HideInInspectorAttribute)));

        if (info.GetCustomAttribute<ReplicatedAttribute>() is { } replicated)
        {
            writer.WriteBoolean("replicated", true);
            writer.WriteBoolean("predicted", replicated.Predicted);
            writer.WriteString("onChanged", replicated.OnChanged ?? "");
        }

        writer.WriteEndObject();
    }
}
