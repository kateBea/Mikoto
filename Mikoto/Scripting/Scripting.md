# Scripting in Mikoto {#scripting}

Gameplay code in Mikoto is a **behaviour**: a class attached to an actor that the engine calls at set moments. You can write behaviours in **C#**, **Lua** or **C++**. All three languages share one API, and one actor can mix them. The model follows Unity's MonoBehaviour for the API and messages. Native C++ uses Unreal's reflection macros.

- **API reference:** generated from `Api/ScriptApi.yaml` at build time as `<build>/Generated/ScriptApi/ScriptingApi.md`. It lists every type, property and function in all three languages.
- **Demos:** Scripting Basic, Scripting Medium and Scripting Advanced (`Mikoto-Editor/Resources/Demos/Scripting_*`). Each shows every feature in the three languages side by side.

## Where scripts live

A project keeps its scripts under `Assets/Scripts`:

| Language | Folder | Built by | A class is |
|---|---|---|---|
| C# | `Assets/Scripts/CSharp` | `dotnet build` of `Mikoto.Scripts.csproj`, in the background | a `Behaviour` subclass |
| Lua | `Assets/Scripts/Lua` | nothing: loaded as is | a file returning a class table |
| C++ | `Assets/Scripts/Cpp` | CMake, in the background, as one module per project | an `MKT_CLASS` deriving from `mikoto::script::Behaviour` |

Script graphs (`.mkscriptgraph`) compile to Lua and run as Lua behaviours.

**Window > Compiler Status** shows the C# and C++ builds. Play waits while a language the scene uses is building, and refuses to start when that build failed.

**To add a behaviour:** use the Inspector's *Behaviours* section, or *Add Component > Scripting*. *Add Component* also adds whatever the class's `RequireComponent` names. You can also drop a script file onto an actor.

**To create a script:** right-click in the Content Browser and choose *Create > Script*. The menu writes a template in the chosen language.

## Messages

The engine calls these methods by name, in Unity's order:

| Message | When |
|---|---|
| `Awake` | once, when the behaviour is created, before any `Start` |
| `OnEnable` / `OnDisable` | when the behaviour or its actor becomes active / inactive |
| `Start` | once, before the behaviour's first `Update` |
| `FixedUpdate` | every physics step (`Time.FixedDeltaTime`) |
| `Update` | every frame |
| `LateUpdate` | every frame, after every `Update` (cameras go here) |
| `OnDestroy` | when the behaviour or its actor is destroyed |
| `OnCollisionEnter` / `Stay` / `Exit` | while touching another collider |
| `OnTriggerEnter` / `Stay` / `Exit` | while overlapping a trigger collider |
| `OnControllerColliderHit` | every frame, for each thing the actor's character controller touches |
| `OnJointBreak` | a joint of the actor needed more force than its `BreakForce` |
| `OnBreak` | pieces came off the actor's `Destructible`, or a hard hit marked it |
| `OnMouseEnter` / `Over` / `Exit` | the pointer comes onto, stays on or leaves a collider of the actor |
| `OnMouseDown` / `Drag` / `Up` | the left button goes down on a collider of the actor, is held, is released |
| `OnBecameVisible` / `OnBecameInvisible` | the actor's meshes come into the main camera's view or leave it |
| `OnTransformParentChanged` / `OnTransformChildrenChanged` | the actor gets another parent, or gains or loses children |
| `OnAudioFinished` / `OnVideoFinished` | the actor's sound or video played to its end |
| `OnParticleSystemStopped` | the last particle of the actor's particle system is gone |
| `OnSceneLoaded` | a level or sub-scene finished loading |
| `OnApplicationFocus` / `Pause` / `Quit` | the game gains or loses the focus, is minimized or restored, or ends |

A message no behaviour implements costs nothing: the engine doesn't look for it. The Scripting Events demo shows each of them.

**Execution order.** Behaviours run in class order: a lower `ExecutionOrder` runs first, and the default is 0. The project table in *Preferences > Project > Script execution order* overrides the order a class declares.

## The same class in three languages

```csharp
using Mikoto;

[RequireComponent(typeof(Renderer))]
public sealed class Spinner : Behaviour
{
    [Tooltip("Degrees per second.")]
    [Range(0f, 360f)]
    public float Speed = 90.0f;

    private void Update() => Transform.Rotate(new Vector3(0.0f, Speed * Time.DeltaTime, 0.0f));
}
```

```lua
local Spinner = {
    RequireComponent = { "Renderer" },
    Properties = {
        Speed = { Default = 90.0, Range = { 0, 360 }, Tooltip = "Degrees per second." },
    },
}

function Spinner:Update()
    self.Transform:Rotate( Vector3( 0, self.Speed * Time.DeltaTime, 0 ) )
end

return Spinner
```

```cpp
#include <MikotoScript.hh>

MKT_CLASS( RequireComponent = ( "Renderer" ) )
class Spinner final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Update() -> void override {
        GetTransform().Rotate( mikoto::script::Vector3{ 0.0f, Speed * mikoto::script::Time::GetDeltaTime(), 0.0f } );
    }

    MKT_PROPERTY( Tooltip = "Degrees per second.", Range = ( 0, 360 ) )
    float Speed{ 90.0f };
};
```

In C++, each property `X` has a getter `GetX()` and a setter `SetX( value )`. Component lookups return `std::optional`. `MikotoMath.hh` adds vector and colour operators, plus `Mathf`, `Dot`, `Cross`, `Lerp` and `Slerp`.

## Fields and the Inspector

Saved fields show in the Inspector. You can edit them during Play, and the running behaviour takes the new value at once.

| What | C# | Lua | C++ |
|---|---|---|---|
| saved field | public field, or `[SerializeField]` private | an entry of `Properties` | `MKT_PROPERTY()` member |
| group heading | `[Header("...")]` | `Header = "..."` | `Header = "..."` (or `Category`) |
| hover text | `[Tooltip("...")]` | `Tooltip = "..."` | `Tooltip = "..."` |
| slider | `[Range(a, b)]` | `Range = { a, b }` | `Range = ( a, b )` |
| lower bound | `[Min(a)]` | `Min = a` | `ClampMin = a` |
| text box | `[Multiline(n)]` | `Lines = n` | `Multiline = n` |
| hidden | `[HideInInspector]` | `Hidden = true` | `HideInInspector` |
| order in Lua | — | `Order = n` (tables have no order) | — |

**Field types:**
- values: bool, int, float, string, Vector2/3/4, Quaternion and Color;
- enums: C# enums, Lua `Type = "Enum", Values = { ... }`, and C++ `MKT_ENUM()` enums;
- references: an actor, an engine component (`Light`, `Rigidbody`, …), a behaviour, or a project file (`Texture`, `Material`, `Model`, `Prefab`, `SceneAsset`, `AudioClip`, `VideoClip`; a shader is a `ComputeShader` or `ShaderMaterial` in C# and a `ShaderFile` in C++);
- scriptable assets;
- lists of any of these.

**Class options:**

| | C# | Lua | C++ |
|---|---|---|---|
| execution order | `[ExecutionOrder(n)]` | `ExecutionOrder = n` | `ExecutionOrder = n` |
| needs a component | `[RequireComponent(typeof(T))]` | `RequireComponent = { "T" }` | `RequireComponent = ( "T" )` |
| one per actor | `[DisallowMultipleComponent]` | `DisallowMultiple = true` | `DisallowMultiple` |
| runs in the editor | `[ExecuteInEditMode]` | `ExecuteInEditMode = true` | `ExecuteInEditMode` |
| Add Component path | `[AddComponentMenu("...")]` | `Menu = "..."` | `Menu = "..."` |

## Other behaviours

Behaviours find each other on an actor as they find components:
- C#: `GetComponent<Spinner>()`;
- Lua: `actor:GetBehaviour( "Spinner" )`;
- C++: `GetBehaviour<Spinner>( actor )`.

Each lookup finds behaviours of its own language only. Across languages, behaviours talk through the scene: components, active actors, triggers or text.

## Adding and removing components

Scripts can give an actor engine components at runtime, with the values the Add Component menu starts with:

| | C# | Lua | C++ |
|---|---|---|---|
| add | `actor.AddComponent<Light>()` | `actor:AddComponent( "Light" )` | `actor.AddComponent<Light>()` |
| remove | `actor.RemoveComponent<Light>()` | `actor:RemoveComponent( "Light" )` | `actor.RemoveComponent<Light>()` |

AddComponent returns the component, or the one the actor already has. It returns null ( nil, nothing ) for Transform, every actor's; for Collider and Renderer, which stand for several components; and for a physics component the scene's physics engine cannot simulate.

**Behaviours while the game runs.** In C#, `actor.AddComponent<Spinner>()` adds a behaviour and returns it, with its Awake and OnEnable run; in C++ `AddBehaviour<Spinner>( actor )` does. In any language, `actor.AddBehaviour( "Spinner" )` adds a behaviour of any language by its class name ( Lua: the file's name ).

**Behaviours of another language.** `HasBehaviour`, `SetBehaviourEnabled`, and `GetBehaviourFloat`, `Bool`, `String` with their setters reach a behaviour's saved fields by class and field name: `actor.SetBehaviourFloat( "Counter", "PerSecond", 2 )`.

## Tags and layers

Each actor has a tag and a layer, picked in the Inspector under its name. Project Settings > Tags and layers lists the project's tags and names its 32 layers. Layer 0 is Default; layer 1 is Ignore Raycast, which physics queries skip unless their mask asks for it.

| | C# | Lua | C++ |
|---|---|---|---|
| compare | `actor.CompareTag("Player")` | `actor:CompareTag( "Player" )` | `actor.CompareTag( "Player" )` |
| find | `Actor.FindWithTag("Player")` | `Actor.FindWithTag( "Player" )` | `Actor::FindWithTag( "Player" )` |
| mask | `LayerMask.GetMask("Ground, Water")` | `LayerMask.GetMask( "Ground, Water" )` | `LayerMask::GetMask( "Ground, Water" )` |
| query | `Physics.Raycast(origin, dir, out hit, 50, mask)` | `Physics.Raycast( origin, dir, 50, mask )` | `Physics::Raycast( origin, dir, hit, 50.0f, mask )` |

A mask has bit n set for layer n, so masks combine with `|`. `Actor.FindActorsWithTag` returns every actor with a tag, and `LayerMask.NameToLayer` and `LayerToName` convert between numbers and names. Setting `Tag` to a tag the project lacks is an error.

## Drawing while testing

`Debug.DrawLine`, `DrawRay`, `DrawBox` and `DrawSphere` draw lines in the scene, depth tested, in the editor only; a built game skips them. Each takes a colour and a duration in seconds of gameplay time. With no duration a line lasts its frame, so draw it every frame to keep it:

```csharp
if (Physics.Raycast(Transform.Position, Transform.Forward, out var hit, 20))
{
    Debug.DrawLine(Transform.Position, hit.Point, Color.Red);
}
```

## Waiting: coroutines and async

| | C# | Lua | C++ |
|---|---|---|---|
| start | `StartCoroutine(Routine())`, `IEnumerator Routine()` | `self:StartCoroutine( function() ... end )` | `StartCoroutine( *this, Routine() )`, `auto Routine() -> Coroutine` |
| wait | `yield return new WaitForSeconds(1)` | `coroutine.yield( WaitForSeconds( 1 ) )` | `co_await WaitForSeconds{ 1.0f }` |
| stop | `StopCoroutine(handle)` | `self:StopCoroutine( handle )` | `StopCoroutine( handle )` |
| async | `await Awaitable.WaitForSecondsAsync(1)` | — | — |

The waits are `WaitForSeconds`, `WaitForSecondsRealtime`, `WaitForFixedUpdate`, `WaitForEndOfFrame`, `WaitUntil` and `WaitWhile`. Scaled waits follow `Time.TimeScale`. Coroutines stop when their behaviour is destroyed.

## Scriptable assets

A scriptable asset is data in a `.mktasset` file of its own, like Unity's ScriptableObject. Every field that names the same file shares one copy.

| | C# | Lua | C++ |
|---|---|---|---|
| declare | `[CreateAssetMenu(MenuName = "...", FileName = "...")] class X : ScriptableAsset` | `Kind = "ScriptableAsset", Menu = "...", FileName = "..."` | `MKT_CLASS( Menu = "...", FileName = "..." ) class X : public mikoto::script::ScriptableAsset` |
| refer to one | `public X? Data;` | `Data = { Type = "ScriptableAsset", Of = "X" }` | `MKT_PROPERTY() const X *Data{};` |

- **To create one:** right-click in the Content Browser and choose *Create > Scriptable asset*.
- **To edit one:** double-click the file.

## Scenes and the game framework

Mikoto follows Unreal's game framework. A game plays in one world from Play to Stop.

**What lives where:**
- **The game layer** outlives every level. It holds the project's **GameInstance** ( Project Settings > Game classes ) and every **GameInstanceSubsystem** class.
- **Each level** gets its own **GameMode**, **GameState** and every **WorldSubsystem** class. A level uses the scene's own GameMode and GameState ( set in Project Settings > Game classes > This scene ), or the project's defaults.
- These objects are script classes of their own kinds, and the engine creates them:
  - in C#, derive from `GameInstance`, `GameInstanceSubsystem`, `GameMode`, `GameState` or `WorldSubsystem`;
  - in Lua, set `Kind = "GameMode"` and so on;
  - in C++, derive from `mikoto::script::GameMode` and so on.
- Their `Awake` is Unreal's Init, and their `OnDestroy` is Shutdown.

**Finding them.**
- C#: `GameInstance.GetSubsystem<T>()` or `GameMode.Get<T>()`.
- Lua: `Game.InstanceActor:GetBehaviour( "Name" )`.
- C++: `GetSubsystem<T>()` or `GetLevelObject<T>()`.

**Changing scenes.**
- `SceneManager.LoadScene( path, fadeSeconds )` opens another level. `LoadSceneWithLoadingScreen` shows a loading scene in between.
- `LoadSceneAdditive` and `UnloadScene` stream sub-scenes in and out.
- `FadeOut`, `FadeIn`, `LoadingProgress`, `IsSceneLoaded` and `ActiveScene` complete the set.
- Two scenes loaded together need different actor ids. The editor's ids are random, so this holds for scenes it saved.

There is no DontDestroyOnLoad. Whatever must persist belongs in the Game Instance or a subsystem.

## Playing together

One machine decides what happens: the *server*, or a *host* that also plays. A game that is played alone is its own
server, so the same scripts run with and without others.

```csharp
public sealed class Door : Behaviour
{
    // What the server has here, everybody has. Each machine hears of the change.
    [Replicated(OnChanged = nameof(OnMoved))]
    public bool IsOpen;

    // Runs on the server. Without RequiresOwner = false only the player who owns the actor may call it.
    [ServerCall(RequiresOwner = false)]
    public void Use()
    {
        Actor? player = Network.FindPlayerActor(Network.Caller);

        if (player is not null && (player.Transform!.Position - Transform.Position).Magnitude < 3f)
        {
            IsOpen = !IsOpen;
            CallClients(nameof(Creak));
        }
    }

    // Runs for every player who has the actor.
    [ClientCall(Unreliable = true)]
    private void Creak() => GetComponent<AudioSource>()!.Play();

    private void OnMoved(bool before) => GetComponent<Animator>()!.SetBool("Open", IsOpen);
}
```

- The actor needs a **Network actor** component. Its position, scale, animator parameters and whether it is active travel
  by themselves; the Inspector chooses component properties, and `[Replicated]` marks fields of scripts.
- On a client such an actor of the scene sleeps until the server has sent it, so another actor's `Start` may come before
  its `Awake`. What the rest of the scene builds on belongs on an actor without the component.
- `Network.Host`, `Network.Connect` and `Network.SearchGames` start and find games. The server gives a player an actor in
  `OnPlayerReady(int player)` by setting its `NetworkActor.Owner`. Only prefabs and actors of the scene can travel.
- A character that shouldn't wait for the server is a `PredictedBehaviour<TInput>`: `ReadInput` says what the player wants,
  and `Simulate` makes one step of it, on the player's machine at once and on the server when the input is there. Fields that
  carry over from step to step are `[Replicated(Predicted = true)]`. With a CharacterController, `Simulate` doesn't read
  `Transform.Position`: the controller has moved further by then. It may set the rotation, from a field that carries over.
- `Network.Raycast` is for shots: the server puts everybody else back to where the shooting player saw them.
- Nothing a player sends is believed. A `ServerCall` checks what it is told, such as how far away the player stands.

In Lua the calls are the tables `ServerCalls` and `ClientCalls`, and a property has `Replicated = true`; a behaviour with
`ReadInput` and `Simulate` is predicted. In C++ they are `MKT_FUNCTION( ServerCall )`, `MKT_PROPERTY( Replicated )` and
`mikoto::PredictedBehaviour<Input>`.

The button beside Play runs the game for up to four players in the editor. They are one program, so static fields are
shared between them: what belongs to one game stays in fields of a behaviour. The demo *Arena* has all of this.

## Your own shaders

A `.slang` file in the project is a shader of its own, compiled when something first uses it and again whenever it is saved.
*Create > Shader* in the Content Browser makes one that already runs. Double-click it for the *Shaders* panel, with its
parameters, its errors and a preview.

```slang
#include "Mikoto.slang"

struct Bird {
    float3 position;
    float3 velocity;
};

struct Flock {
    RWBuffer<Bird> birds;
    float deltaTime;
    [Range( 0, 10 )] float speed = 4;
};
MKT_SHADER_PARAMETERS( Flock, flock );

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void Fly( uint3 id : SV_DispatchThreadID ) {
    Bird bird = flock.birds[id.x];
    bird.position += bird.velocity * flock.speed * flock.deltaTime;
    flock.birds[id.x] = bird;
}
```

`Mikoto.slang` brings the parameter types ( `Buffer<T>`, `RWBuffer<T>`, `Texture`, `RWTexture`, `RayScene` ) and what a shader
asks the engine: `GetTime`, `ToScreen`, `SampleDepth`, `SampleNormal` and others. `[Range( a, b )]` and `[Color]` are for the
editor, and an initializer is the value when nobody sets one.

```csharp
public sealed class Birds : Behaviour
{
    public ComputeShader Simulation = null!;   // files, chosen in the Inspector
    public ShaderMaterial Look = null!;

    private GraphicsBuffer<Bird> _birds = null!;

    private void Start() => _birds = new GraphicsBuffer<Bird>(10_000);

    private void Update()
    {
        Simulation.Set("birds", _birds);
        Simulation.Set("deltaTime", Time.DeltaTime);
        Simulation.Dispatch("Fly", 10_000);              // threads, not groups

        Look.Set("birds", _birds);
        Graphics.DrawProcedural(Look, vertices: 3, instances: 10_000);
    }

    private void OnDestroy() => _birds.Dispose();
}
```

- **Calls run in order.** Each dispatch sees what the ones before it wrote, and everything is drawn after all of them.
- **Buffers and textures** stay until `Dispose`. When Play ends the rest goes, and the Console says how many were forgotten.
  `ReadAsync` brings a buffer back a few frames later, without a wait.
- **What is drawn** ( `DrawProcedural`, `DrawMesh` ) comes after the scene and is hidden behind nearer things. It writes light
  before tone mapping, where 1 is about white paper in daylight. It casts no shadow and is in no reflection.
- **A screen effect** needs no script: a struct that implements `IScreenEffect`, chosen in a post-process material whose
  category is *Custom*.
- **A pass of your own** is a `RenderPass`: `Register` declares textures and tasks with everything they read and write, and
  `View.Main.AddPass( pass, ViewStage.AfterToneMapping )` puts it into the frame. In C++ it is `AddRenderPass( *this, pass, stage )`.
  Only passes can trace rays, with `view.Scene`.
- **A mistake** never stops the game. A shader that doesn't compile goes on as it was before; a call that doesn't fit is left
  out, and the Console says why, once.

In Lua, `ComputeShader.Load( "Assets/Shaders/Flock.slang" )`, `SetNumber`, `SetVector`, `SetBuffer` and `Dispatch` do the same;
the data of a buffer is a `buffer`, or a table of numbers. Passes are for C# and C++. In C++ a field is a `ShaderFile`, and
`ComputeShader::Load( file.mPath )` makes the shader.

Shaders of a project need Vulkan or Direct3D 12; `Graphics.IsSupported` tells. The demo *Shader Lab* has all of this.

## Hot reload

You can save a script during Play:
- **Lua** reloads at once. The editor also checks the project's Lua scripts, for syntax and types, and reports in Compiler Status.
- **C# and C++** rebuild in the background, then swap in.

Running behaviours are re-created with their fields kept.

## Lua

Mikoto's Lua is [Luau](https://luau.org): Lua 5.1 with types, string interpolation, `+=`, `continue` and `if a then b else c` as a value. Scripts end in `.lua` or `.luau`.

- **`Vector3` is a value**, like a number: it makes no garbage, and it can't be changed in place. Write `v = Vector3( v.X, 2, v.Z )`, not `v.Y = 2`. `==` compares it exactly.
- **A whole-number field says so.** `Count = { Default = 3 }` is a Float; `Count = { Type = "Int", Default = 3 }` is an Int.
- **Every script has globals of its own.** What scripts share goes in the table `Shared`, or in a behaviour they find.
- **No `require`.** Get other behaviours with `actor:GetBehaviour( "Name" )`.
- **Not in Luau:** the operators `& | ~ << >>` ( use `bit32` ), `goto`, integers as a type of their own ( every number is a double ), and the libraries `io` and `package`.

**Types** are optional. The engine's API is known to the checker, so a misspelled property shows in Compiler Status even in a script without a type. `--!strict` on the first line checks everything, `--!nocheck` nothing:

```lua
--!strict
local Turret = {
    Properties = {
        Target = { Type = "Actor" },
        Range = { Default = 6 },
    },
}

type Turret = typeof( Turret ) & Behaviour & { Target: Actor?, Range: number }

function Turret.Update( self: Turret )
    if self.Target then
        self.Transform:LookAt( self.Target.Transform.Position )
    end
end

return Turret
```

A type error does not stop a script from running; a syntax error does.

**Endless loops** end by themselves: a call into a script that runs for over two seconds is stopped with an error that names the line, and the game goes on. `lua_time_limit` in `app-config.toml` changes the time. Built games have no limit.

**Native code.** A script that starts with `--!native` is compiled to machine code when it loads. That helps loops that do maths ( a simulation, procedural geometry ), often several times over. It does nothing for calls into the engine. Say what the types are ( `position: Vector3` ), as the compiler then needs no checks. Compiler Status says whether a script runs as native code, and why not.

**Visual Studio Code.** Install the extension Luau Language Server ( JohnnyMorganz.luau-lsp ). The editor writes the engine's types to `Scripts/Lua/mikoto.d.luau` in the project's cache folder. In the workspace settings:

```json
{
  "luau-lsp.platform.type": "standard",
  "luau-lsp.types.definitionFiles": { "@mikoto": "Assets/.cache/Scripts/Lua/mikoto.d.luau" },
  "files.associations": { "*.lua": "luau" }
}
```

The demo Lua Lab shows all of this.

## Native modules

The editor writes the C++ module's `CMakeLists.txt` into the project cache. Before compiling, MikotoHeaderTool reads the `MKT_` markers in the headers, the way Unreal Header Tool does. It writes each class's description and registers the class. Keep reflected classes in headers (`.hh`, `.h`, `.hpp`) and their code in `.cpp` or `.cc` files.

**Debugging.** Start the editor from Visual Studio, or attach to it, and set breakpoints in your `.cpp` files. You can save and rebuild while the debugger is attached: the editor runs a copy of the module with its own `.pdb`, so the build can write the originals.
