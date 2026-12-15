# Scripting Basic

A first look at scripting in Mikoto: five stations, each running the same small class in C#, Lua and C++ side by side. Open it from the World selector, press Play, then click the Game view.

Walk with WASD ( Shift runs, Space jumps ); hold the right mouse button to orbit and use the wheel to zoom. R puts the player back at the start.

## Stations

1. **The lifecycle** ( `LifecycleLog` ): Awake, OnEnable, Start, FixedUpdate, Update, LateUpdate, OnDisable and OnDestroy, counted on screen. Press Z: each log disables itself for two seconds.
2. **Transform and Time** ( `Spinner` ): turning and bobbing at speeds per second with `Time.DeltaTime` and `Time.Elapsed`.
3. **Input** ( `KeyHopper` ): hold J, K or L to make the C#, Lua or C++ cube hop; the readouts show the key, the mouse position and its left button.
4. **Debug and the Console** ( `Greeter` ): press N to log a message, a warning and an error from each language; open Window > Console to read them.
5. **Fields in the Inspector** ( `Pulse` ): select a cube during Play and change its Tint, Speed, Amplitude or Label.

## Where the scripts are

- C#: `Assets/Scripts/CSharp` ( one project, `Mikoto.Scripts.csproj`, built by the editor in the background )
- Lua: `Assets/Scripts/Lua` ( one class per file )
- C++: `Assets/Scripts/Cpp` ( one module, built by the editor with CMake; MKT_ macros mark what the Inspector sees )

The player is the shared `ThirdPersonPlayer` C# behaviour. Scripting Medium and Scripting Advanced go further.
