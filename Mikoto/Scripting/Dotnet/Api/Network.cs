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
using Mikoto.Hosting;

namespace Mikoto
{
    public partial class Behaviour
    {
        /// <summary>Runs a ServerCall of this behaviour on the server: <c>CallServer(nameof(Use), 3)</c>. On the server itself it runs at once.</summary>
        /// <param name="method">The method's name.</param>
        /// <param name="arguments">What it takes: the types a field can be saved in, and structs of them.</param>
        public void CallServer(string method, params object?[] arguments) => SendServerCall(method, NetworkCodec.WriteAll(arguments));

        /// <summary>Runs a ClientCall of this behaviour for every player who has its actor. Only the server can.</summary>
        /// <param name="method">The method's name.</param>
        /// <param name="arguments">What it takes: the types a field can be saved in, and structs of them.</param>
        public void CallClients(string method, params object?[] arguments) => SendClientCall(0, method, NetworkCodec.WriteAll(arguments));

        /// <summary>Runs a ClientCall of this behaviour for one player. Only the server can.</summary>
        /// <param name="player">The player, from 1.</param>
        /// <param name="method">The method's name.</param>
        /// <param name="arguments">What it takes: the types a field can be saved in, and structs of them.</param>
        public void CallPlayer(int player, string method, params object?[] arguments) => SendClientCall(player, method, NetworkCodec.WriteAll(arguments));
    }

    /// <summary>A behaviour its player doesn't wait for, such as a character that walks.</summary>
    /// <remarks>
    /// Simulate runs at once on the machine of the actor's owner, on the server when the input gets there, and again on the
    /// owner's machine if the server came to another result. The same input has to come to the same result, so it reads
    /// nothing but the input, its own fields marked <c>[Replicated(Predicted = true)]</c> and the actor.
    /// </remarks>
    /// <typeparam name="TInput">A struct of public fields a behaviour could save: small, because it is sent all the time.</typeparam>
    public abstract class PredictedBehaviour<TInput> : Behaviour, IPredictedBehaviour where TInput : struct
    {
        /// <summary>What the player wants now. Called only on the owner's machine, once per physics step.</summary>
        protected abstract TInput ReadInput();

        /// <summary>One step of it.</summary>
        protected abstract void Simulate(in TInput input, float step);

        string IPredictedBehaviour.ReadInput() => NetworkCodec.Write(ReadInput());

        bool IPredictedBehaviour.Simulate(JsonElement input, float step)
        {
            if (!NetworkCodec.TryRead(input, typeof(TInput), Reference.World, out var value))
            {
                return false;
            }

            Simulate((TInput)value!, step);
            return true;
        }
    }
}

namespace Mikoto.Hosting
{
    /// <summary>What the host needs of a PredictedBehaviour, whatever its input is.</summary>
    internal interface IPredictedBehaviour
    {
        string ReadInput();

        bool Simulate(JsonElement input, float step);
    }

    /// <summary>Values that go to other machines and come from them: those a field can have, and structs of them.</summary>
    /// <remarks>Fields are written as FieldCodec saves them; a struct is the array of its public fields.</remarks>
    internal static class NetworkCodec
    {
        internal static string WriteAll(object?[] values) => WriteText(writer =>
        {
            writer.WriteStartArray();

            foreach (var value in values)
            {
                WriteValue(writer, value, value?.GetType());
            }

            writer.WriteEndArray();
        });

        internal static string Write(object? value) => WriteText(writer => WriteValue(writer, value, value?.GetType()));

        private static string WriteText(Action<Utf8JsonWriter> write)
        {
            var buffer = new System.Buffers.ArrayBufferWriter<byte>();

            using (var writer = new Utf8JsonWriter(buffer))
            {
                write(writer);
            }

            return System.Text.Encoding.UTF8.GetString(buffer.WrittenSpan);
        }

        private static void WriteValue(Utf8JsonWriter writer, object? value, Type? type)
        {
            if (value == null || type == null)
            {
                writer.WriteNullValue();
                return;
            }

            if (FieldCodec.Shape(type) is { } shape)
            {
                FieldCodec.Write(writer, value, shape);
                return;
            }

            writer.WriteStartArray();

            foreach (var field in FieldsOf(type))
            {
                WriteValue(writer, field.GetValue(value), field.FieldType);
            }

            writer.WriteEndArray();
        }

        /// <summary>False for a value that isn't of the type: another machine can send anything.</summary>
        internal static bool TryRead(JsonElement element, Type type, ulong world, out object? value)
        {
            value = null;

            if (FieldCodec.Shape(type) is { } shape)
            {
                if (element.ValueKind == JsonValueKind.Null)
                {
                    return !type.IsValueType;
                }

                var reader = new FieldReader(world);
                object? late = null;
                value = FieldCodec.Read(element, shape, type, reader, component => late = component);
                reader.Pending.ForEach(resolve => resolve());
                value ??= late;

                // A reference to an actor this machine doesn't have is null; a number that is none is an error.
                return value != null || shape.Kind is FieldKind.Actor or FieldKind.Component;
            }

            var fields = FieldsOf(type);

            if (element.ValueKind != JsonValueKind.Array || element.GetArrayLength() != fields.Length || type.IsPrimitive)
            {
                return false;
            }

            var result = Activator.CreateInstance(type)!;

            for (var index = 0; index < fields.Length; ++index)
            {
                if (!TryRead(element[index], fields[index].FieldType, world, out var member))
                {
                    return false;
                }

                fields[index].SetValue(result, member);
            }

            value = result;
            return true;
        }

        // In the order they are declared, on every machine.
        private static FieldInfo[] FieldsOf(Type type) =>
            type.IsValueType && !type.IsPrimitive ? type.GetFields(BindingFlags.Instance | BindingFlags.Public).OrderBy(field => field.MetadataToken).ToArray() : [];
    }
}
