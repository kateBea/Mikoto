# Scripting Basic

A first look at scripting in Mikoto: five stations, each running the same small class in C#, Lua and C++ side by side. Open it from the World selector, press Play, then click the Game view.

Walk with WASD ( Shift runs, Space jumps ); hold the right mouse button to orbit and use the wheel to zoom. R puts the player back at the start.

## Stations

### The lifecycle

A behaviour is a class on an actor. The engine calls its messages by name, in Unity's order: Awake and OnEnable when it is created, Start before its first frame, then FixedUpdate ( physics steps ), Update and LateUpdate every frame, OnDisable and OnDestroy at the end.

Each log below is the same class in C#, Lua and C++ ( LifecycleLog ). Press Z: each disables itself for two seconds ( OnDisable, OnEnable ).

### Transform and time

Transform holds where an actor is: LocalPosition, LocalEulerAngles, LocalScale, their world forms, and Rotate, Translate and LookAt.

Update runs once a frame, and frames vary: multiply speeds by Time.DeltaTime ( seconds since the last frame ) so motion is per second. Time.Elapsed is the time since Play started.

Each cube runs Spinner: Rotate plus a sine of Time.Elapsed.

### Input

Input reads the keyboard, mouse and gamepads while the game view has focus: GetKey while held, GetKeyDown and GetKeyUp for the one frame a key goes down or up, MousePosition, GetMouseButton.

Hold J, K or L: the C#, Lua or C++ cube hops ( KeyHopper ), and the readout above it shows what Input sees.

### Debug and the console

Debug.Log, Debug.LogWarning and Debug.LogError write to the Console, with the level's color; Lua's print does too. Errors a script makes show there once, with the line that threw.

Press N: each sphere's Greeter logs at every level. Open the Console ( Window > Console ) to read them.

### Fields in the inspector

A behaviour's fields show in the Inspector: public fields in C#, Properties in Lua, MKT_PROPERTY members in C++, with Header, Tooltip and Range. Their saved values come back in Play.

Select a cube during Play and change its Tint, Speed, Amplitude or Label: the running behaviour takes the new value at once.

## Where the scripts are

- C#: `Assets/Scripts/CSharp` ( one project, `Mikoto.Scripts.csproj`, built by the editor in the background )
- Lua: `Assets/Scripts/Lua` ( one class per file )
- C++: `Assets/Scripts/Cpp` ( one module, built by the editor with CMake; MKT_ macros mark what the Inspector sees )

The player is the shared `ThirdPersonPlayer` C# behaviour. Scripting Medium and Scripting Advanced go further.
