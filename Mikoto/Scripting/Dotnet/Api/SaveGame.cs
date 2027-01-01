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

using System.Text.Json;
using System.Text.Json.Serialization;

namespace Mikoto;

public static partial class SaveGame
{
    /// <summary>Saves a value: a class, struct or record of numbers, texts, lists, dictionaries, vectors and colors.</summary>
    /// <remarks>Its public fields and properties are saved. An actor or a component can't be: save what it is instead, such as its name.</remarks>
    /// <param name="slot">The slot's name.</param>
    /// <param name="value">What to save.</param>
    /// <returns>False when it can't be written; the slot's old save is still there then.</returns>
    public static bool Write<T>(string slot, T value) => WriteText(slot, JsonSerializer.Serialize(value, CreateOptions()));

    /// <summary>What <see cref="Write{T}"/> saved, or the type's default ( null for a class ) without a save.</summary>
    /// <remarks>Fields that the save doesn't have keep what the type gives them, so an old save still loads after a field was added.</remarks>
    /// <param name="slot">The slot's name.</param>
    public static T? Read<T>(string slot)
    {
        var text = ReadText(slot);

        if (text.Length == 0)
        {
            return default;
        }

        try
        {
            return JsonSerializer.Deserialize<T>(text, CreateOptions());
        }
        catch (JsonException exception)
        {
            Debug.LogError($"The saved game '{slot}' is damaged or of another type: {exception.Message}");
            return default;
        }
    }

    /// <summary>The names of all slots with a save, the newest first.</summary>
    public static string[] List() => GetSlots().Split('\n', StringSplitOptions.RemoveEmptyEntries);

    // New ones each time: options keep what they learned about a game's types, which would keep its assembly loaded
    // after the scripts were built again.
    private static JsonSerializerOptions CreateOptions() => new()
    {
        IncludeFields = true,
        WriteIndented = true,
        Converters =
        {
            new NumbersConverter<Vector2>(value => [value.X, value.Y], numbers => new Vector2(numbers[0], numbers[1])),
            new NumbersConverter<Vector3>(value => [value.X, value.Y, value.Z], numbers => new Vector3(numbers[0], numbers[1], numbers[2])),
            new NumbersConverter<Vector4>(value => [value.X, value.Y, value.Z, value.W], numbers => new Vector4(numbers[0], numbers[1], numbers[2], numbers[3])),
            new NumbersConverter<Quaternion>(value => [value.X, value.Y, value.Z, value.W], numbers => new Quaternion(numbers[0], numbers[1], numbers[2], numbers[3])),
            new NumbersConverter<Color>(value => [value.R, value.G, value.B, value.A], numbers => new Color(numbers[0], numbers[1], numbers[2], numbers[3])),
            new UnsaveableConverter(),
        },
    };

    // A vector as a list of its numbers, without what it works out from them.
    private sealed class NumbersConverter<T>(Func<T, float[]> toNumbers, Func<float[], T> fromNumbers) : JsonConverter<T> where T : struct
    {
        public override T Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
        {
            var numbers = JsonSerializer.Deserialize<float[]>(ref reader, options);

            if (numbers is null || numbers.Length != toNumbers(default).Length)
            {
                throw new JsonException($"A {typeof(T).Name} needs {toNumbers(default).Length} numbers.");
            }

            return fromNumbers(numbers);
        }

        public override void Write(Utf8JsonWriter writer, T value, JsonSerializerOptions options)
        {
            writer.WriteStartArray();

            foreach (var number in toNumbers(value))
            {
                writer.WriteNumberValue(number);
            }

            writer.WriteEndArray();
        }
    }

    // Actors and components are other ones the next time the game runs.
    private sealed class UnsaveableConverter : JsonConverter<Object>
    {
        public override bool CanConvert(Type type) => typeof(Object).IsAssignableFrom(type);

        public override Object Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options) => throw MakeError(type);

        public override void Write(Utf8JsonWriter writer, Object value, JsonSerializerOptions options) => throw MakeError(value.GetType());

        private static NotSupportedException MakeError(Type type) => new($"SaveGame can't keep a {type.Name}. Save what it is instead, such as its name.");
    }
}
