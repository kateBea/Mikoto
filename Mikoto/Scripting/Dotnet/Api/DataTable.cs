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

using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Mikoto;

public static partial class DataTable
{
    /// <summary>The rows of a .csv file as objects, in their order.</summary>
    /// <remarks>Cells go to the public fields and properties named like their columns; capitals don't matter. Empty cells leave what the type gives them.</remarks>
    /// <param name="path">The file, relative to the project.</param>
    public static List<T> Read<T>(string path)
    {
        // New ones each time: options keep what they learned about a game's types, which would keep its assembly loaded
        // after the scripts were built again.
        var options = new JsonSerializerOptions
        {
            IncludeFields = true,
            PropertyNameCaseInsensitive = true,
            NumberHandling = JsonNumberHandling.AllowReadingFromString,
            Converters = { new JsonStringEnumConverter(), new TextConverter() },
        };

        return JsonSerializer.Deserialize<List<T>>(ReadText(path), options) ?? [];
    }

    // A name may look like a number.
    private sealed class TextConverter : JsonConverter<string>
    {
        public override string? Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options) => reader.TokenType switch
        {
            JsonTokenType.String => reader.GetString(),
            JsonTokenType.True => "true",
            JsonTokenType.False => "false",
            _ => Encoding.UTF8.GetString(reader.ValueSpan),
        };

        public override void Write(Utf8JsonWriter writer, string value, JsonSerializerOptions options) => writer.WriteStringValue(value);
    }
}
