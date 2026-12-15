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

using System.Collections;
using System.Collections.Concurrent;
using System.Runtime.CompilerServices;

namespace Mikoto;

// Coroutines and async/await, as Unity has them:
// https://docs.unity3d.com/Manual/Coroutines.html and
// https://docs.unity3d.com/Manual/async-await-support.html
// The engine calls the scheduler at three points of each frame ( BehaviourTick ): after Update,
// after each FixedUpdate and at the end of the frame. Everything resumes on the engine thread.

/// <summary>When in the frame a wait can end ( the engine's BehaviourTick, same order ).</summary>
internal enum CoroutineTick : uint
{
    AfterUpdate,
    AfterFixedUpdate,
    EndOfFrame,
}

/// <summary>Something a coroutine yields to wait ( Unity's YieldInstruction ).</summary>
public abstract class YieldInstruction
{
    /// <summary>Whether the wait is over at this point of the frame.</summary>
    internal abstract bool IsReady(CoroutineTick tick);
}

/// <summary>Waits for scaled seconds ( Time.TimeScale slows it; 0 pauses it ).</summary>
public sealed class WaitForSeconds(float seconds) : YieldInstruction
{
    private readonly double _wake = Time.Elapsed + seconds;

    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.AfterUpdate && Time.Elapsed >= _wake;
}

/// <summary>Waits for real seconds, whatever the time scale ( a pause menu's timer ).</summary>
public sealed class WaitForSecondsRealtime(float seconds) : YieldInstruction
{
    private readonly double _wake = Time.UnscaledElapsed + seconds;

    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.AfterUpdate && Time.UnscaledElapsed >= _wake;
}

/// <summary>Resumes after the next FixedUpdate, before its physics step.</summary>
public sealed class WaitForFixedUpdate : YieldInstruction
{
    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.AfterFixedUpdate;
}

/// <summary>Resumes at the end of the frame, after every LateUpdate.</summary>
public sealed class WaitForEndOfFrame : YieldInstruction
{
    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.EndOfFrame;
}

/// <summary>Waits until the condition holds, checked once a frame after Update.</summary>
public sealed class WaitUntil(Func<bool> condition) : YieldInstruction
{
    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.AfterUpdate && condition();
}

/// <summary>Waits while the condition holds, checked once a frame after Update.</summary>
public sealed class WaitWhile(Func<bool> condition) : YieldInstruction
{
    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.AfterUpdate && !condition();
}

/// <summary>A wait of your own: resumes once KeepWaiting turns false ( Unity's CustomYieldInstruction ).</summary>
public abstract class CustomYieldInstruction : YieldInstruction
{
    public abstract bool KeepWaiting { get; }

    internal override bool IsReady(CoroutineTick tick) => tick == CoroutineTick.AfterUpdate && !KeepWaiting;
}

/// <summary>A running coroutine; yield it to wait for it, or pass it to StopCoroutine.</summary>
public sealed class Coroutine : YieldInstruction
{
    internal Coroutine(IEnumerator routine, Behaviour owner)
    {
        Routine = routine;
        Owner = owner;
    }

    internal IEnumerator Routine { get; }
    internal Behaviour Owner { get; }
    internal object? Waiting { get; set; }

    /// <summary>The frame it last yielded in: what waits for Update resumes in a later frame, as in Unity.</summary>
    internal uint SuspendedFrame { get; set; }

    /// <summary>Whether the coroutine ran to its end or was stopped.</summary>
    public bool IsDone { get; internal set; }

    internal override bool IsReady(CoroutineTick tick) => IsDone;
}

/// <summary>Runs every coroutine and awaited wait of each world.</summary>
internal static class CoroutineScheduler
{
    private sealed class Resumption(YieldInstruction? wait, Action continuation, uint frame)
    {
        internal YieldInstruction? Wait { get; } = wait;
        internal Action Continuation { get; } = continuation;
        internal uint Frame { get; } = frame;
    }

    private static readonly Dictionary<ulong, List<Coroutine>> Coroutines = new();
    private static readonly Dictionary<ulong, List<Resumption>> Resumptions = new();

    // Work posted from other threads ( a Task finishing on the thread pool ); it runs at the next
    // AfterUpdate of whichever world ticks first.
    private static readonly ConcurrentQueue<(SendOrPostCallback Callback, object? State)> Posted = new();

    /// <summary>The world whose scripts run now, set by the behaviour host at each entry.</summary>
    [ThreadStatic]
    internal static ulong CurrentWorld;

    internal static Coroutine Start(Behaviour owner, IEnumerator routine)
    {
        var coroutine = new Coroutine(routine, owner);
        var world = owner.Reference.World;

        if (!Coroutines.TryGetValue(world, out var list))
        {
            list = new List<Coroutine>();
            Coroutines.Add(world, list);
        }

        list.Add(coroutine);

        // As in Unity, the coroutine runs up to its first yield before StartCoroutine returns.
        Advance(coroutine);
        return coroutine;
    }

    internal static void Stop(Coroutine coroutine)
    {
        coroutine.IsDone = true;
    }

    internal static void StopAll(Behaviour owner)
    {
        if (!Coroutines.TryGetValue(owner.Reference.World, out var list))
        {
            return;
        }

        foreach (var coroutine in list)
        {
            if (ReferenceEquals(coroutine.Owner, owner))
            {
                coroutine.IsDone = true;
            }
        }
    }

    /// <summary>Resumes the continuation once the wait is over ( null: the next AfterUpdate ).</summary>
    internal static void Schedule(YieldInstruction? wait, Action continuation)
    {
        if (!Resumptions.TryGetValue(CurrentWorld, out var list))
        {
            list = new List<Resumption>();
            Resumptions.Add(CurrentWorld, list);
        }

        list.Add(new Resumption(wait, continuation, Time.FrameCount));
    }

    internal static void Post(SendOrPostCallback callback, object? state) => Posted.Enqueue((callback, state));

    /// <summary>Runs what is due at this point of the frame; true if anything ran.</summary>
    internal static bool Tick(ulong world, CoroutineTick tick)
    {
        var ran = false;

        if (tick == CoroutineTick.AfterUpdate)
        {
            while (Posted.TryDequeue(out var work))
            {
                Run(() => work.Callback(work.State), "a posted continuation");
                ran = true;
            }
        }

        if (Resumptions.TryGetValue(world, out var resumptions) && resumptions.Count > 0)
        {
            // Continuations can schedule more: those wait for the next tick.
            var due = resumptions.FindAll(resumption => IsLaterFrame(tick, resumption.Frame) &&
                (resumption.Wait == null ? tick == CoroutineTick.AfterUpdate : resumption.Wait.IsReady(tick)));
            resumptions.RemoveAll(due.Contains);

            foreach (var resumption in due)
            {
                Run(resumption.Continuation, "an awaited continuation");
                ran = true;
            }
        }

        if (Coroutines.TryGetValue(world, out var list) && list.Count > 0)
        {
            foreach (var coroutine in list.ToArray())
            {
                if (coroutine.IsDone || !IsDue(coroutine, tick))
                {
                    continue;
                }

                Advance(coroutine);
                ran = true;
            }

            list.RemoveAll(coroutine => coroutine.IsDone);
        }

        return ran;
    }

    /// <summary>Drops a world's waits when its scripts stop.</summary>
    internal static void EndWorld(ulong world)
    {
        Coroutines.Remove(world);
        Resumptions.Remove(world);
    }

    // A coroutine of a deactivated actor stops, as in Unity; disabling only the behaviour does not.
    private static bool IsDue(Coroutine coroutine, CoroutineTick tick)
    {
        if (!coroutine.Owner.Actor.ActiveInHierarchy)
        {
            coroutine.IsDone = true;
            return false;
        }

        if (!IsLaterFrame(tick, coroutine.SuspendedFrame))
        {
            return false;
        }

        return coroutine.Waiting switch
        {
            null => tick == CoroutineTick.AfterUpdate,
            YieldInstruction instruction => instruction.IsReady(tick),
            _ => tick == CoroutineTick.AfterUpdate,
        };
    }

    // Unity resumes what waits for Update after the next frame's Updates, not the current one's.
    private static bool IsLaterFrame(CoroutineTick tick, uint frame) => tick != CoroutineTick.AfterUpdate || Time.FrameCount > frame;

    // Steps the routine once; a yielded IEnumerator becomes a child coroutine to wait for.
    private static void Advance(Coroutine coroutine)
    {
        try
        {
            if (!coroutine.Routine.MoveNext())
            {
                coroutine.IsDone = true;
                return;
            }

            coroutine.Waiting = coroutine.Routine.Current is IEnumerator nested ? Start(coroutine.Owner, nested) : coroutine.Routine.Current;
            coroutine.SuspendedFrame = Time.FrameCount;
        }
        catch (Exception exception)
        {
            coroutine.IsDone = true;
            Debug.LogError($"{coroutine.Owner.GetType().Name} coroutine: {exception}");
        }
    }

    private static void Run(Action action, string what)
    {
        try
        {
            action();
        }
        catch (Exception exception)
        {
            Debug.LogError($"{what}: {exception}");
        }
    }
}

/// <summary>Resumes async methods on the engine thread, at the next AfterUpdate.</summary>
internal sealed class EngineSynchronizationContext : SynchronizationContext
{
    public override void Post(SendOrPostCallback callback, object? state) => CoroutineScheduler.Post(callback, state);

    public override SynchronizationContext CreateCopy() => this;
}

/// <summary>
/// Awaitable waits for async methods ( Unity's Awaitable ):
/// <c>await Awaitable.WaitForSecondsAsync(2);</c>. They resume on the engine thread at the same
/// points as the matching coroutine waits.
/// </summary>
public sealed class Awaitable : INotifyCompletion
{
    private readonly YieldInstruction? _wait;
    private bool _completed;

    private Awaitable(YieldInstruction? wait)
    {
        _wait = wait;
    }

    /// <summary>Resumes after the next Update.</summary>
    public static Awaitable NextFrameAsync() => new(null);

    /// <summary>Resumes after scaled seconds.</summary>
    public static Awaitable WaitForSecondsAsync(float seconds) => new(new WaitForSeconds(seconds));

    /// <summary>Resumes after the next FixedUpdate.</summary>
    public static Awaitable FixedUpdateAsync() => new(new WaitForFixedUpdate());

    /// <summary>Resumes at the end of the frame.</summary>
    public static Awaitable EndOfFrameAsync() => new(new WaitForEndOfFrame());

    public Awaitable GetAwaiter() => this;

    public bool IsCompleted => _completed;

    public void OnCompleted(Action continuation)
    {
        CoroutineScheduler.Schedule(_wait, () =>
        {
            _completed = true;
            continuation();
        });
    }

    public void GetResult()
    {
    }
}

public abstract partial class Behaviour
{
    /// <summary>Runs routine as a coroutine: up to its first yield now, the rest across frames.</summary>
    public Coroutine StartCoroutine(IEnumerator routine) => CoroutineScheduler.Start(this, routine);

    /// <summary>Stops a coroutine this behaviour started.</summary>
    public void StopCoroutine(Coroutine coroutine) => CoroutineScheduler.Stop(coroutine);

    /// <summary>Stops every coroutine this behaviour started.</summary>
    public void StopAllCoroutines() => CoroutineScheduler.StopAll(this);
}
