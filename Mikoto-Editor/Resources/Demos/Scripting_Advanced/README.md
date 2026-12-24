# Scripting Advanced

Every scripting feature in C#, Lua and C++ side by side, and a small game that uses all three languages together. Open it from the World selector, press Play, then click the Game view.

Walk with WASD ( Shift runs, Space jumps ); hold the right mouse button to orbit and use the wheel to zoom. R puts the player back at the start.

## Stations

1. **Execution order** ( `OrderFirst`, `OrderSecond`, `OrderThird` ): three behaviours on one actor, run in their ExecutionOrder whatever their order on the actor; DisallowMultiple.
2. **Parents, children and spaces** ( `Watcher` ): LookAt with an actor field, a child's local and world position, TransformPoint.
3. **Time scale** ( `TimeControl` ): T, Y and U change Time.TimeScale; scaled and unscaled time, FixedUpdate per second.
4. **Coroutines and async** ( `Countdown` ): G counts down, H finishes; C# async/await with Awaitable, Lua coroutines with WaitUntil, C++20 co_await; StopCoroutine.
5. **Every kind of field** ( `FieldZoo` ): values, enums, references to actors, components, behaviours and files, lists, Header/Tooltip/Range/Min/Multiline/hidden.
6. **Hot reload** ( `HotReload` ): edit and save during Play; fields survive the reload.
7. **Script graphs**: `Assets/Graphs/SpinOnKey.mkscriptgraph` runs as a Lua behaviour; hold M.

## The gem game ( east of the stations )

Press Enter in the arena, collect the 12 gems before the time runs out and stay clear of the turrets' bolts.

- `GemGame` and `PlayerHealth` ( C# ) run the rounds, the HUD and the lives; their rules are `GameRules` assets ( `Assets/Data/CSharp/Easy` and `Hard` ).
- `Gem` ( Lua ) spins, bobs and hides itself on OnTriggerEnter.
- `Turret` ( C++ ) aims and fires copies of its bolt; its `TurretTuning` assets ( `Assets/Data/Cpp/Calm` and `Fierce` ) are native scriptable assets.

The behaviours talk only through the scene ( active gems, trigger hits ), so each language stays on its own.
