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

using System.Runtime.InteropServices;
using System.Text;

namespace Mikoto;

/// <summary>An actor in a world: what every object crosses the native boundary as.</summary>
/// <remarks>
/// Matches abi::ActorRef in MikotoScriptAbi.g.hh. Zeros are no actor. Instance names one of
/// several behaviours on the actor, and is zero for everything else.
/// </remarks>
[StructLayout(LayoutKind.Sequential)]
public readonly struct ActorRef : IEquatable<ActorRef>
{
    public readonly ulong World;
    public readonly ulong Actor;
    public readonly ulong Instance;

    public ActorRef(ulong world, ulong actor, ulong instance = 0)
    {
        World = world;
        Actor = actor;
        Instance = instance;
    }

    public bool IsNull => Actor == 0;

    /// <summary>The actor this reference belongs to, without the instance.</summary>
    public ActorRef Owner => new(World, Actor);

    public bool Equals(ActorRef other) => World == other.World && Actor == other.Actor && Instance == other.Instance;

    public override bool Equals(object? value) => value is ActorRef other && Equals(other);

    public override int GetHashCode() => HashCode.Combine(World, Actor, Instance);

    public static bool operator ==(ActorRef a, ActorRef b) => a.Equals(b);

    public static bool operator !=(ActorRef a, ActorRef b) => !a.Equals(b);
}

/// <summary>A call on an actor that no longer exists ( destroyed, or its world closed ).</summary>
public sealed class MissingActorException(string member)
    : InvalidOperationException($"{member}: the actor is gone.");

/// <summary>A call the engine refused; the Console says why.</summary>
public sealed class ScriptApiException(string member)
    : InvalidOperationException($"{member}: the engine refused the call ( see the Console ).");

/// <summary>The engine's table and the helpers the generated layer ( ScriptApi.g.cs ) calls.</summary>
internal static unsafe class ScriptApi
{
    private const int Ok = 1;
    private const int MissingObject = 0;

    internal static ScriptApiTable* Table;

    /// <summary>Takes the engine's table, refusing one built from another ScriptApi.yaml.</summary>
    internal static void Bind(void* table)
    {
        var candidate = (ScriptApiTable*)table;

        if (candidate == null || candidate->Size != (uint)sizeof(ScriptApiTable) || candidate->Hash != ScriptApiTable.ExpectedHash)
        {
            throw new InvalidOperationException("Mikoto.ScriptCore was built against another scripting API than the engine's. Rebuild the editor.");
        }

        Table = candidate;
    }

    internal static void Check(int status, string member)
    {
        if (status == Ok)
        {
            return;
        }

        if (status == MissingObject)
        {
            throw new MissingActorException(member);
        }

        throw new ScriptApiException(member);
    }

    /// <summary>A NUL-terminated UTF-8 copy of text, for string arguments.</summary>
    internal static byte[] Utf8(string? text)
    {
        text ??= string.Empty;
        var bytes = new byte[Encoding.UTF8.GetByteCount(text) + 1];
        Encoding.UTF8.GetBytes(text, bytes);
        return bytes;
    }
}
