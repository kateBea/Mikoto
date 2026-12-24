# Mikoto

Mikoto is a game engine in C++26 with its own editor. This is the reference of its C++ interface, made
from the comments in its headers. To write a game you rarely need it: scripts in C#, Lua and C++ have
[a guide of their own](@ref scripting).

## Where to start

| To | Read |
|---|---|
| draw with nothing but the graphics layer | [rhi](@ref mikoto::renderer::rhi), from [IGpuDevice](@ref mikoto::renderer::rhi::IGpuDevice) on |
| add a pass to the renderer | [renderer](@ref mikoto::renderer) |
| work with worlds, actors and components | [scene](@ref mikoto::scene), from [World](@ref mikoto::scene::World) on |
| load models, textures and sounds | [asset](@ref mikoto::asset) |
| add a panel to the editor | [editor](@ref mikoto::editor) |
| write game code | [the scripting guide](@ref scripting) |

## Modules

Each module is a folder under `Mikoto/` with a namespace of its own inside `mikoto`.

| Module | Holds |
|---|---|
| [core](@ref mikoto::core) | types, reference counting, settings, services |
| [memory](@ref mikoto::memory), [threading](@ref mikoto::threading) | allocators and their profiler, worker threads |
| [filesystem](@ref mikoto::filesystem), [platform](@ref mikoto::platform) | files and caches, windows and input |
| [network](@ref mikoto::network) | HTTP client and server |
| [rhi](@ref mikoto::renderer::rhi) | one interface over Vulkan, Direct3D 12, Direct3D 11 and OpenGL |
| [renderer](@ref mikoto::renderer) | the frame graph and everything that draws a world |
| [asset](@ref mikoto::asset), [material](@ref mikoto::material) | loading, and what surfaces are made of |
| [animation](@ref mikoto::animation), [physics](@ref mikoto::physics), [audio](@ref mikoto::audio), [particles](@ref mikoto::particles) | what moves and sounds |
| [text](@ref mikoto::text), [ui](@ref mikoto::ui), [mediaplayer](@ref mikoto::mediaplayer) | letters, HTML-like interfaces, video |
| [scene](@ref mikoto::scene), [scripting](@ref mikoto::scripting) | worlds, and the game code in them |
| [engine](@ref mikoto::engine) | starts all of it and runs the frame |
| [editor](@ref mikoto::editor), [runtime](@ref mikoto::runtime) | the two applications |

## Conventions

These hold everywhere, so single functions don't repeat them:

- **`Find…` may fail** and returns null or an empty value. **`Get…` doesn't**: what it names has to exist.
- **`Try…` and functions that return `bool`** say with it whether they did anything.
- **Failure.** What a caller can't foresee throws a [RuntimeException](@ref mikoto::core::RuntimeException),
  such as a missing file or a failed device call. Mistakes in the calling code are assertions.
- **Handles** ( `…Handle`, [Ref](@ref mikoto::core::Ref) ) share ownership. Raw pointers and references never do.
- **Threads.** A class may be used from one thread at a time unless its description says otherwise.
- **Units.** Meters, kilograms, seconds and radians. Light is in lux, lumens and nits. Colors are linear.
- **Axes.** Y is up and the camera looks along -Z.
- **`…Description` and `…CreateInfo`** structs hold what something is made from. Their `Set…` functions
  return the struct, so calls can be chained.
- **Names.** `mMember`, `kConstant`, `eEnumerator`.

Backends aren't listed: they do what their interface says. Functions without a description do what
their name says.
