# Scripting Medium

Scripts working together: seven stations of behaviours that use each other, physics, coroutines, new actors, the engine's components, input actions and scriptable assets, each in C#, Lua and C++ side by side. Open it from the World selector, press Play, then click the Game view.

Walk with WASD ( Shift runs, Space jumps ); hold the right mouse button to orbit and use the wheel to zoom. R puts the player back at the start.

## Stations

1. **Several behaviours, one actor** ( `Spinner`, `SpinBooster` ): hold B and the boosters find their spinners ( GetComponent ) and speed them up.
2. **Physics from scripts** ( `LaserScanner`, `Bouncer`, `TriggerPad` ): raycasts that stop on the posts or on you; V throws the crates with AddForce and OnCollisionEnter reports each landing; the pads report OnTriggerEnter and OnTriggerExit.
3. **Coroutines** ( `TrafficLight` ): one loop per light that waits with WaitForSeconds; hold P to keep the lights red ( WaitWhile ).
4. **Making and removing actors** ( `Fountain` ): Instantiate fills a pool of balls, SetActive reuses them, X destroys them.
5. **Engine components** ( `Showcase` ): J, K or L changes a dancer's animation ( Animator ), puffs particles, plays a chime ( AudioSource ) and counts on the screen ( Canvas ); the lamps flicker ( Light ).
6. **Input actions** ( `ActionMeter` ): Horizontal, Vertical and Jump from Project Settings > Input actions, on the keyboard or a gamepad.
7. **Scriptable assets** ( `ColorScheme`, `SchemeLamp` ): Warm and Cool files in `Assets/Data`, one set per language; open one during Play and change its colours.

## Where the scripts are

- C#: `Assets/Scripts/CSharp`; Lua: `Assets/Scripts/Lua`; C++: `Assets/Scripts/Cpp`.
- `Assets/Audio/Chime.wav` is a synthesized bell made for this demo.

The player is the shared `ThirdPersonPlayer` C# behaviour.
