# Scripting Advanced

Every scripting feature in C#, Lua and C++ side by side, and a small game that uses all three languages together. Open it from the World selector, press Play, then click the Game view.

Walk with WASD ( Shift runs, Space jumps ); hold the right mouse button to orbit and use the wheel to zoom. R puts the player back at the start.

## Stations

### Execution order

Each actor holds OrderThird, OrderFirst and OrderSecond, in that order. ExecutionOrder sets when a class runs among the others: lower first, 0 by default ( [ExecutionOrder] in C#, ExecutionOrder = n in Lua, MKT_CLASS( ExecutionOrder = n ) in C++ ). Preferences > Project > Script execution order overrides it per project.

DisallowMultiple keeps a second copy off the same actor.

### Parents, children and spaces

A child's LocalPosition is in its parent's space; Position is in the world. Turn the parent and the child moves with it.

Each head faces you ( LookAt, with the player in its Target field ), and its moon is a child: its local position never changes, its world position follows the head. TransformPoint maps one to the other.

### Time scale

Time.TimeScale slows or speeds up the game: DeltaTime, Elapsed, FixedUpdate and coroutine waits follow it; UnscaledDeltaTime and UnscaledElapsed do not ( menus and pause screens use them ).

T, Y and U set it to the C#, Lua and C++ behaviour's Scale and back to 1. Watch everything slow down, the gems here included.

### Coroutines and async

Press G: each counts down from 3 and waits for you to hold K. C# uses an async method ( await Awaitable.WaitForSecondsAsync ); Lua a coroutine ( coroutine.yield( WaitForSeconds( 1 ) ), then WaitUntil ); C++ a C++20 coroutine ( co_await WaitForSeconds ).

Press G again midway: the old countdown stops ( StopCoroutine ).

### Every kind of field

Select a cube: its Inspector shows a field of every kind, values ( bool, int, float, text, vectors, color, enum ), references ( an actor, a component, a behaviour, a file ) and lists, with Header, Tooltip, Range, Min, Multiline and hidden fields.

Change them during Play: the readouts and the colors follow.

### Hot reload

Change a script during Play and save it. Lua reloads at once; C# and C++ rebuild in the background ( Window > Compiler Status ) and swap in. Running behaviours keep their fields: Count carries on.

Try it: edit Message in HotReload.cs, HotReload.lua or HotReload.hh, or the glow color, and save.

### Script graphs

A script graph is a behaviour drawn as nodes ( Window > Script Graph ). It compiles to Lua and runs like a Lua behaviour.

This cube runs Graphs/SpinOnKey.mkscriptgraph: hold M and it turns. Open the file to see the nodes: Update, Input.GetKey, Branch, Get Rotation, Add Vector3, Set Rotation.

### The gem game

Collect the 12 gems before the time runs out. The turrets fire at you: three hits and the round is lost. Press Enter to start.

Three languages in one game: GemGame and PlayerHealth are C#, each Gem is Lua, each Turret is C++. The rules ( C# ) and the turret tuning ( C++ ) are scriptable assets in Assets/Data.

## The gem game ( east of the stations )

Press Enter in the arena, collect the 12 gems before the time runs out and stay clear of the turrets' bolts.

- `GemGame` and `PlayerHealth` ( C# ) run the rounds, the HUD and the lives; their rules are `GameRules` assets ( `Assets/Data/CSharp/Easy` and `Hard` ).
- `Gem` ( Lua ) spins, bobs and hides itself on OnTriggerEnter.
- `Turret` ( C++ ) aims and fires copies of its bolt; its `TurretTuning` assets ( `Assets/Data/Cpp/Calm` and `Fierce` ) are native scriptable assets.

The behaviours talk only through the scene ( active gems, trigger hits ), so each language stays on its own.
