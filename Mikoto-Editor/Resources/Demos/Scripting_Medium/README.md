# Scripting Medium

Scripts working together: seven stations of behaviours that use each other, physics, coroutines, new actors, the engine's components, input actions and scriptable assets, each in C#, Lua and C++ side by side. Open it from the World selector, press Play, then click the Game view.

Walk with WASD ( Shift runs, Space jumps ); hold the right mouse button to orbit and use the wheel to zoom. R puts the player back at the start.

## Stations

### Several behaviours, one actor

An actor can hold many behaviours, in any language. They find each other as they find components: GetComponent<Spinner>() in C#, actor:GetBehaviour( "Spinner" ) in Lua, GetBehaviour<Spinner>( actor ) in C++. RequireComponent adds the needed one with the behaviour.

Each cube has a Spinner and a SpinBooster. Hold B: the boosters speed their spinners up and light the cubes.

### Physics from scripts

Physics.Raycast finds what a ray hits: each scanner sweeps and its beam stops on the posts ( or on you ). Press V: the crates jump with Rigidbody.AddForce, and OnCollisionEnter reports each landing. Walk onto a pad: OnTriggerEnter and OnTriggerExit, since a trigger collider reports overlaps instead of colliding.

### Coroutines

A coroutine is a function that can wait: IEnumerator and yield in C#, coroutine.yield in Lua, co_await in C++. StartCoroutine runs it; WaitForSeconds, WaitUntil and WaitWhile pause it between frames.

Each light runs its colors in one loop with no timers in Update. Hold P to keep the lights on red ( WaitWhile ).

### Making and removing actors

Actor.Instantiate copies an actor ( with its children, components and behaviours ); Actor.Destroy removes one. Each fountain copies its hidden ball until its pool is full, then reuses the oldest ball with SetActive: no new actors once the pool is full.

Press X: the pools are destroyed and fill again.

### Engine components

Scripts drive the engine's components: each lamp flickers ( Light ), and J, K or L makes its dancer change dance ( Animator.CrossFade ), puffs particles ( ParticleSystem.Restart ), plays a chime ( AudioSource.PlayClip ) and counts presses on the screen ( Canvas.SetText, top right ).

### Input actions

Input actions name what the player does, not which key: Project Settings > Input actions binds Horizontal, Vertical and Jump to WASD, the arrows and a gamepad's left stick and south button. Input.GetAxis and GetActionDown read them by name.

Walk, use the arrows or a gamepad: the pucks follow the actions.

### Scriptable assets

A scriptable asset is data in a file of its own ( Unity's ScriptableObject ): a ColorScheme class, and Warm and Cool files made from it ( Assets/Data ). Each lamp's SchemeLamp names one file; lamps that name the same file share it.

Open a file ( double-click it in the Content Browser ) and change its colors during Play: every lamp that uses it follows.

## Where the scripts are

- C#: `Assets/Scripts/CSharp`; Lua: `Assets/Scripts/Lua`; C++: `Assets/Scripts/Cpp`.
- `Assets/Audio/Chime.wav` is a synthesized bell made for this demo.

The player is the shared `ThirdPersonPlayer` C# behaviour.
