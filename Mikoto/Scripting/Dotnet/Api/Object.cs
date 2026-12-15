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

namespace Mikoto;

/// <summary>Anything bound to an actor ( Unity's Object ): the actor itself and its components.</summary>
/// <remarks>
/// Two wrappers of the same actor compare equal. A wrapper outlives its actor: using it then
/// throws MissingActorException, and IsAlive says false.
/// </remarks>
public abstract class Object : IEquatable<Object>
{
    private protected Object(ActorRef reference)
    {
        Reference = reference;
    }

    /// <summary>The actor this object belongs to, as the engine names it.</summary>
    /// <remarks>The behaviour runtime binds a behaviour's reference after creating it.</remarks>
    public ActorRef Reference { get; internal set; }

    public bool Equals(Object? other) => other is not null && Reference == other.Reference;

    public override bool Equals(object? value) => value is Object other && Equals(other);

    public override int GetHashCode() => Reference.GetHashCode();

    public static bool operator ==(Object? a, Object? b) => a is null ? b is null : a.Equals(b);

    public static bool operator !=(Object? a, Object? b) => !(a == b);
}

/// <summary>A part of an actor that GetComponent returns ( Unity's Component ).</summary>
public abstract partial class Component : Object
{
    private protected Component(ActorRef reference) : base(reference)
    {
    }

    /// <summary>The actor this component belongs to.</summary>
    public Actor Actor => Actor.Wrap(Reference.Owner)!;

    /// <summary>The actor's transform.</summary>
    public Transform Transform => Transform.Wrap(Reference.Owner)!;
}
