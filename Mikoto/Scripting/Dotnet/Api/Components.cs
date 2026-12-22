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

using System.Linq;
using Mikoto.Hosting;

namespace Mikoto;

// GetComponent and its relatives ( Unity's names ): engine components through ComponentTypes
// ( ScriptApi.g.cs ), behaviours through the behaviour host's live instances.
public sealed partial class Actor
{
    /// <summary>The actor's component or behaviour of type T, or null.</summary>
    public T? GetComponent<T>() where T : Component => (T?)GetComponent(typeof(T));

    /// <summary>The actor's component or behaviour of this type, or null.</summary>
    public Component? GetComponent(Type type)
    {
        if (ComponentTypes.TryGet(type, out var kind, out var wrap))
        {
            return HasComponent(kind) ? wrap(Reference) : null;
        }

        foreach (var behaviour in BehaviourHost.GetBehaviours(Reference))
        {
            if (type.IsInstanceOfType(behaviour))
            {
                return behaviour;
            }
        }

        return null;
    }

    /// <summary>
    /// The actor's engine component of type T, added with the values the editor's Add Component
    /// menu starts with when it has none; null when T cannot be added ( Transform, Collider,
    /// Renderer, or a physics component the scene's engine cannot simulate ). A behaviour class is
    /// always added, once more if the actor has one; its Awake and OnEnable have run on return.
    /// </summary>
    public T? AddComponent<T>() where T : Component
    {
        if (typeof(Behaviour).IsAssignableFrom(typeof(T)))
        {
            return AddBehaviour(typeof(T).FullName!, BehaviourLanguage.CSharp) ? GetComponents<T>()[^1] : null;
        }

        if (ComponentTypes.TryGet(typeof(T), out var kind, out var wrap))
        {
            return AddEngineComponent(kind) ? (T)wrap(Reference) : null;
        }

        return null;
    }

    /// <summary>Removes the actor's engine component of type T; true when there was one.</summary>
    public bool RemoveComponent<T>() where T : Component =>
        ComponentTypes.TryGet(typeof(T), out var kind, out _) && RemoveEngineComponent(kind);

    /// <summary>GetComponent, for an if: true with the component when the actor has one.</summary>
    public bool TryGetComponent<T>(out T component) where T : Component
    {
        component = GetComponent<T>()!;
        return component != null;
    }

    /// <summary>Every behaviour of type T on the actor ( an engine component type gives at most one ).</summary>
    public T[] GetComponents<T>() where T : Component
    {
        if (ComponentTypes.TryGet(typeof(T), out _, out _))
        {
            var single = GetComponent<T>();
            return single == null ? Array.Empty<T>() : new[] { single };
        }

        return BehaviourHost.GetBehaviours(Reference).OfType<T>().ToArray();
    }

    /// <summary>The first T on this actor or a descendant, depth first in child order.</summary>
    public T? GetComponentInChildren<T>() where T : Component
    {
        if (GetComponent<T>() is { } own)
        {
            return own;
        }

        if (Transform is not { } transform)
        {
            return null;
        }

        for (var index = 0; index < transform.ChildCount; ++index)
        {
            if (transform.GetChild(index)?.Actor.GetComponentInChildren<T>() is { } found)
            {
                return found;
            }
        }

        return null;
    }

    /// <summary>The first T on this actor or an ancestor, nearest first.</summary>
    public T? GetComponentInParent<T>() where T : Component
    {
        for (var current = this; current != null; current = current.Transform?.Parent?.Actor)
        {
            if (current.GetComponent<T>() is { } found)
            {
                return found;
            }
        }

        return null;
    }
}

public abstract partial class Component
{
    /// <summary>The component of type T on the same actor, or null.</summary>
    public T? GetComponent<T>() where T : Component => Actor.GetComponent<T>();

    /// <summary>TryGetComponent on the same actor.</summary>
    public bool TryGetComponent<T>(out T component) where T : Component => Actor.TryGetComponent(out component);

    /// <summary>GetComponentInChildren from the same actor.</summary>
    public T? GetComponentInChildren<T>() where T : Component => Actor.GetComponentInChildren<T>();

    /// <summary>GetComponentInParent from the same actor.</summary>
    public T? GetComponentInParent<T>() where T : Component => Actor.GetComponentInParent<T>();
}
