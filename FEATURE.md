# Mikoto Features

Mikoto is an experimental C++26 game engine and editor under active development.
This checklist describes the current implementation, rather than feature parity
between every graphics backend or a guarantee of production readiness.

- [x] Implemented. **EXPERIMENTAL** and **WIP** entries have the limitations stated beside them.
- [ ] Not available as a complete feature. Existing scaffolding is identified where applicable.

Unchecked features are not automatically scheduled. The roadmap below separates
the next priorities from longer-term candidates; release versions are not assigned yet.

## Rendering

- [x] Vulkan rendering backend
- [x] Direct3D 12 rendering backend (feature parity and driver validation ongoing)
- [x] Graphics API abstraction through the RHI
- [x] Shader reflection for programs on the RHI: pipeline and input layouts made from compiled shaders, resources bound by name (Vulkan and D3D12)
- [x] Compiled pipelines kept between starts (Vulkan and D3D12)
- [x] Runtime shader compilation through Slang
- [x] Bindless resource access and buffer device addressing on supported backends
- [x] Frame graph with resource dependencies, barriers and transient resource management
- [x] Clustered forward PBR shading with a depth/normal prepass
- [x] Metallic/roughness materials, normal maps, emissive textures and alpha masking
- [x] Transparent materials with sorted alpha blending
- [x] Double-sided materials and mirrored-instance handling
- [x] GPU indirect drawing and mesh instancing
- [x] Persistent geometry/material slots and sparse GPU updates
- [x] GPU frustum culling (draw/batch bounds; conservative handling of animated meshes)
- [x] Perspective and orthographic cameras
- [x] Separate Scene and Game cameras/views
- [x] Spring arm follow camera (Unreal's Spring Arm): a component on the camera actor that follows a target over one shoulder, with zoom range, pivot height near/far, auto shoulder swap, a sphere-swept collision test against static colliders, follow lag, an aim framing (closer, tighter, narrower field of view) and a screen-centre aim point for scripts; `SpringArm` in C#, Lua and C++ (EXPERIMENTAL)
- [x] Camera render-to-texture through `TextureRenderComponent`: independent raster/path-traced captures, selectable resolution, 30/60/120 FPS capture limits, Base Color or Emissive material overrides, and serialized camera references/settings (EXPERIMENTAL; Vulkan/D3D12, compatible GPU required for path tracing)
- [x] MSAA with a resolve that keeps bright edges smooth, and coverage for cut-out leaves
- [x] Infinite editor grid
- [x] Two shading paths to choose from: Clustered Forward, and Deferred with a visibility buffer and one packed surface per pixel
- [x] One light grid ( clusters 64 pixels wide, 32 slices deep ) for meshes, terrain, grass, hair, water, fog and decals
- [x] Dedicated transfer and compute queues in Vulkan and Direct3D 12
- [x] Async compute scheduled by the frame graph
- [x] Order-independent transparency ( AVBOIT )
- [ ] Height, bump, displacement and parallax mapping
- [ ] Improve the renderer's dedicated 2D rendering path
- [x] Occlusion culling against last frame's depth and this one's
- [x] Levels of detail made on import, chosen by their error on screen, for the camera and for shadows; levels from a file ( `_LOD1` )
- [x] Far trees as lit cards with photos from many directions, baked by a click or on import, also for the cells of a world partition that aren't loaded
- [x] Virtual geometry: clusters chosen by their error on screen, streamed, for solid, cut-out and swaying meshes, plants stored as building blocks, far crowns as voxels (EXPERIMENTAL; mesh shaders)
- [x] Your own shaders without rebuilding the engine: compute, materials, screen effects and passes of a script's own from C#, Lua and C++, reloaded when saved; demo Shader Lab
- [x] Projected decals: boxes binned in the light clusters and applied to the surface before lighting (colour, normal, roughness, metallic, occlusion, emission), with sort order, decal layers, angle/depth/distance fades, `.mktdecal` assets, editor placement with box handles, runtime spawning from scripts, atlas frames and flipbooks, per-material decal response, terrain and transparent receivers, and the same decals in ray tracing and the path tracer; material decals (a surface material evaluated in decal space) through a compute DBuffer in raster; mesh decals blended over the surface beneath or drawn through the DBuffer; a decal cluster heatmap and binning statistics (EXPERIMENTAL)
- [x] Grass: blades or custom meshes generated on the GPU from the terrain patches in view, with a density budget, wind, per-layer placement and settings, a far look in the terrain's material, and grass in ray tracing
- [ ] Foliage placement tools (trees, bushes, rocks)
- [x] Strand hair and fur: grooms, a hair material, light scattering between strands, shadows, wind, and cards for far away
- [x] Skin with light that spreads below the surface, and eyes with a cornea, an iris and light gathering on it; demo Portrait
- [x] Fog with even, height and local volumes, lit by all lamps, one with the haze of the atmosphere
- [x] Smoke, fire, steam and dust: simulated on the GPU or played from OpenVDB files; demo Smoke Lab
- [x] Weather: rain, snow, sand, wet ground, puddles, tracks in snow, mist, lightning, from place to place and over time; demo Weather Cycle
- [x] Sea and lakes: an FFT ocean (JONSWAP, TMA and Phillips spectra, waves spread by wavelength, swell) with foam that grows on crests and fades behind them, light through thin crests, caustics from the waves, shore waves, ripples and wakes, and an underwater view with its own look per water
- [x] Sea states: calm, breeze, rough and storm built in, `.mktsea` assets, and blending from one to another without a break in the waves; a Water panel with a wave profile and debug views, and wind and swell arrows in the viewport
- [x] Rivers along splines: width, depth, speed and foam, falls as sheets of water, ends that turn into the lake or sea they meet, a bed carved into the terrain, and a flow baked from a shallow-water simulation around rocks and bends
- [x] Dry areas that keep water out of a boat's hull or a room below the sea: surface, underwater view and buoyancy stop at them
- [x] Water in ray tracing and the path tracer: infinite oceans and rivers with the same waves and foam as raster
- [x] Script classes `Water` (surface, foam and current at a position, sea states) and `DryArea`; demos Sea States and River
- [x] Visibility buffer
- [ ] General split-screen/camera compositing workflow
- [ ] Complete OpenGL and Direct3D 11 backend parity (backend code exists)

## Terrain and landscape

- [x] Terrain entities with configurable sections, component counts, vertex spacing, height scale and base elevation (EXPERIMENTAL)
- [x] Pure height field: one 16-bit or 32-bit height per point with a range per terrain, read by rendering, water, clouds, grass, ray tracing and collision; a GPU quadtree for level of detail and an adaptive virtual texture for the layers
- [x] Landscape mode after Unreal's: Manage, Sculpt and Paint, with a viewport toolbar, rings that show the brush, and one undo step per stroke
- [x] Sculpt tools: Sculpt, Smooth, Flatten, Ramp, Thermal and Hydro erosion, Noise, Visibility (holes), Mirror, Copy and Stamp; circle, alpha and pattern brushes with four falloffs, rotation, spacing and jitter, and twenty shipped masks
- [x] Edit layers that can be hidden, faded, locked and reordered: sculpt layers, path layers that follow a spline (roads, river beds) and erosion layers
- [x] Eight material layers: painted, or automatic by height and slope; height blending, triplanar mapping, and relief from the layers' height maps as real geometry close to the camera
- [x] Import and export of 16-bit height maps (PNG and raw) and layer masks, Fit to Data, and generated noise; GPU generation of combined Perlin/fBm heights
- [x] A landscape can be split into tiles that world partition loads by distance; brush strokes keep the tiles' edges together
- [x] Terrain in picking, shadows, decals and ray tracing, with holes and cut-out materials open to rays
- [x] Script classes `Terrain` (height, normal, layer, sculpting and painting while playing) and `Spline`; demo Terrain Workshop

## Lighting and shadows

- [x] Point, spot and directional lights
- [x] Photometric light units: directional lights in lux, point and spot lights in lumens (a spot spreads them over its cone, as in Unreal), area lights in nits; glTF candela converted on import; one documented scale constant ( `Renderer/Core/LightUnits.hh` ) brings them to shader units
- [x] Clustered light assignment
- [x] Dynamic spot-light shadows
- [x] Point-light shadows using six shadow views
- [x] Cascaded directional shadows
- [x] Alpha-masked shadow casters
- [x] Shadow caster culling and configurable shadow quality
- [x] Terrain as a shadow caster, and casters at any distance toward the sun
- [x] Lamps' shadow maps in one texture, sized by importance and kept while nothing in reach moves; area lights cast too
- [x] Contact shadows, and shadows that get softer the farther they fall ( High and Ultra )
- [x] HDR skyboxes and environment lighting
- [x] Image-based lighting with irradiance, prefiltered specular environment maps and a BRDF lookup
- [x] Atmospheric scattering and aerial perspective
- [x] Volumetric clouds that cast shadows and follow the weather
- [x] Screen-space ambient occlusion: SSAO, GTAO and CORTAO; reflections have an occlusion of their own
- [x] Screen-space reflections
- [x] Hardware ray-traced shadows, reflections and bounced light (EXPERIMENTAL; compatible GPU required)
- [x] Many lamps with ray-traced shadows for one ray per pixel ( ReSTIR )
- [x] Virtual shadow maps for the sun (EXPERIMENTAL)
- [x] Bounced light without ray tracing: probe volumes baked in the editor
- [x] Separate ray-tracing shader tables with explicit record selection, setup-time builds and command-context binding (Vulkan 1.3 / D3D12)
- [x] Progressive path tracing with sample and bounce controls, spectral rendering and resampling ( ReSTIR DI, GI and PT ) (EXPERIMENTAL)
- [x] Denoisers side by side: NRD, OIDN and DLSS Ray Reconstruction
- [x] Lights in kelvin, presets for lamps, suns, skies and glowing surfaces, and sky pictures set in lux
- [x] Area lights
- [x] Ray-traced ambient occlusion (RTAO)
- [ ] Coloured/translucent shadow transmission
- [ ] Baked lightmaps and partially baked shadows
- [x] Reflection probes: box and sphere probes captured with the full scene renderer into prefiltered cubemaps, with separate influence and proxy volumes, parallax correction, priority and blend distance, Baked or Realtime ( on load, every frame one face at a time, or via scripting ), used by forward, visibility-buffer, transparent, subsurface, terrain and water shading in place of the sky; viewport volume drawing and the `ReflectionProbe` script class (EXPERIMENTAL; specular only, captured at load rather than saved to disk)
- [ ] Planar reflections
- [ ] Ambient occlusion volumes
- [x] Sky visibility for volumes and reflection probes: how much of the sky's light comes into a room
- [ ] Complete physically based camera/lens simulation for path-traced depth of field

## Post processing

- [x] Tone mapping: ACES 2.0, AgX, Gran Turismo 7, Khronos PBR Neutral, Uncharted 2, Reinhard and linear, all on one middle grey; HDR10 output
- [x] Exposure in EV100: automatic, fixed, or from aperture, shutter and ISO, with a curve that keeps night dark
- [x] Local exposure: dark and bright parts of a picture brought closer together
- [x] Light meter, exposure in false colors, and a color chart
- [x] Bloom as a lens spreads light, or as a glow over a threshold
- [x] Cinematic raster depth of field with bokeh sprites and autofocus on a distance, an actor or a point of the picture
- [x] Physical lens controls: filmback, focal length, aperture, focus distance and diaphragm shape
- [x] Depth-of-field quality settings and focus-layer visualization
- [x] Chromatic aberration with intensity and direction controls
- [x] Selection outlines using jump flooding
- [ ] LUT colour grading and expanded colour correction
- [x] Motion blur by shutter angle
- [x] Temporal anti-aliasing (TAA), SMAA and DLAA
- [ ] Dedicated SSAA resolve/downsampling mode
- [ ] Temporal upscaling
- [ ] Lens flare, lens dirt, film grain, vignette and lens distortion (placeholder passes)

## Particles

- [x] Particle authoring preview with playback/step, grouped emitter settings, presets and `.mktpart` load/save; isolated CPU/GPU preview with street HDR, ground and infinite grid
- [x] Scene-owned particle emitters with CPU simulation
- [x] Instanced camera-facing particle rendering
- [x] Burst and continuous emission, lifetime, acceleration and damping controls
- [x] Colour and size changes over particle lifetime
- [x] Deterministic per-emitter random sequences
- [x] Play, pause, restart, clear and stop-emitting controls
- [x] Serialized emitter recipes and `.mktpart` presets
- [x] Particle effects with multiple emitters.
- [x] Optional GPU compute particle simulation and depth sorting (experimental; CPU/GPU selector in the Renderer panel)
- [x] Textured particles, flipbooks, sprites lit from six sides, and mesh particles
- [ ] Particle collisions, lighting and shadows
- [ ] Soft intersections with scene depth
- [ ] Unified sorting of particles and transparent meshes
- [x] Particles in bloom and depth of field

## HUD and text

- [x] Canvas drawing: rectangles, lines, sprites and text
- [x] Interactive buttons, toggles and sliders
- [x] Canvas-owned widget hierarchy with stable IDs, inspector editing and scene serialization
- [x] Pointer interaction on all canvas widget types, hover/press feedback, keyboard focus and slider capture
- [x] Lua canvas events and widget access by stable ID
- [x] Anchored/stretched layout and sprite sizing/blending options
- [x] Scene text and screen-space text
- [x] Text drawn from its curves with SlugHorn's Slug bands in one stream for world text, screen text, canvases and sprites: supersampled when small, gamma-corrected edges, screen lines on whole pixels
- [x] Outline, shadow and glow for text and canvas text, in font sizes, with scene serialization, the Inspector and `Text` in C#, Lua and C++
- [x] World text that casts shadows, and 3D letters with depth, bevels and front and side materials ( meshes shared by equal letters; path traced too ) (EXPERIMENTAL)
- [x] `.mktfont` font assets: the weight of a variable font and fallback fonts for characters it lacks; GPOS kerning
- [x] Colour emoji with bundled Noto fallback and HarfBuzz shaping of supported emoji sequences
- [x] File-driven Unicode/emoji debug layer
- [x] Unicode text utilities, glyph lookup and kerning
- [x] Text alignment, size and colour controls
- [x] JSON-based localization service with language selection and translation lookup
- [x] HTML/CSS game UI with RmlUi 6.3: UI Document component ( .rml documents styled by .rcss ) over the screen or as world panels drawn in the scene with depth; data models declared in the document ( variables, lists, two-way bindings, data events ), gradients, transitions and animations; pointer, keyboard, text and gamepad input in the runtime and the Game view; `UiDocument` in C#, Lua and C++ and a C# `UiBuilder` for interfaces made in code; Content Browser templates, hot reload, RmlUi's element inspector and Save as file in the editor; demos UI Basic and UI Advanced (EXPERIMENTAL; no blur, shadow or mask filters, rounded clipping is square)
- [ ] Improve the engine's own GUI rendering and widget system
- [ ] Integrated localized-text authoring/binding in HUD components

## Scene and editor

- [x] EnTT entity component system
- [x] Entity hierarchy, parenting and world transforms
- [x] YAML scene/project serialization
- [x] Dockable Dear ImGui editor panels
- [x] Scene viewport and Game preview
- [x] Play, pause and simulation workflows
- [x] Object picking, selection and transform gizmos
- [x] Outlines from OutlineComponent ( groups, widths, fading, through or hidden behind objects ) and the editor's selection, with antialiased silhouettes and separable jump flood with MSAA
- [x] Inspector editing for scene components
- [x] Content browser with filtering, thumbnails and drag-and-drop workflows
- [x] Prefab creation/instantiation and a prefab browser (editing workflows remain limited)
- [x] Material editor with live preview and material asset persistence
- [x] Scene/project workspace operations with save/discard/cancel handling and progress reporting
- [x] Console, runtime console and compiler-status panels
- [x] Editor themes and preferences
- [x] Dockable editing Viewport panel with a top-level editor toolbar, flat theme-aware buttons and fading tooltips. Multiple independent scenes/views are not implemented yet.
- [x] Syntax-highlighted Lua, C#, and C++ script previews using the maintained goossens/ImGuiColorTextEdit, with Mikoto identifiers, line numbers, and shared Inspector/Hierarchy/Script Graph integration
- [x] AI agents drive the editor through its MCP server: about fifty tools to read and edit scenes, assets, scripts, render settings and Play, screenshots, the console and stats, every edit one undo step; bearer tokens, one-time client approval, read-only mode, per-tool switches, tool search, agent memory, skills and generated configurations for Claude Code, Codex, Cursor, VS Code and Gemini
- [x] Assistant panel hosting coding agents ( Claude Code, Codex, Gemini CLI, OpenCode, Cursor or a custom command ) through the Agent Client Protocol, with streamed messages, tool calls, plans, permission prompts and chats kept per project
- [ ] Multiple-entity selection
- [ ] Select entities by clicking their viewport overlay icons
- [x] Dear ImGui drawn by the engine: one renderer on the frame graph for all four graphics APIs, text drawn from the font's curves on Vulkan and D3D12, custom drawings inside panels, and the interface's GPU time in Stats
- [x] Translate the remaining editor UI using the existing localization system
- [x] Complete undo/redo workflow (menu entries are placeholders)
- [ ] Material browser panel with asset tracking (panel scaffold only)
- [ ] Animation browser panel with asset tracking (panel scaffold only)
- [ ] General asset dependency/reference inspector
- [ ] Nested prefab overrides, variants and a dedicated prefab editing workflow
- [ ] Material node graph with generated Slang shaders
- [x] Material graph authoring: surface/post-process/particle domain rules, typed connections, cycle/output validation, texture previews, named comment groups and saved layout
- [x] Validated Mikoto material graph YAML export with typed values, explicit connections, editor preview and copy
- [x] SurfaceMaterial naming and standalone ParticleMaterial assets; legacy PhysicalMaterial asset loading preserved
- [ ] Slang function generation and pipeline integration for authored material graphs
- [ ] Theme system to select and apply, serialize and load themes

## Animation

- [x] Skeletal animation import and playback through Ozz
- [x] Multiple glTF skeletons per model, mesh-to-rig skin bindings and independent character poses with synchronized clip playback
- [x] GPU skinning cache with vertex-shader fallback
- [x] Clip playback speed, looping and crossfades
- [x] Animation graphs as files (`.mktanimgraph`) shared by characters: clips, blend spaces, additive poses, masked layers, nested state machines and rigs, steered by parameters
- [x] Clip settings (`.mktclips`): events scripts hear (`OnAnimationEvent`), curves, root motion that moves the actor or its character controller
- [x] Float, integer, boolean and trigger parameters with transition conditions
- [x] Animation Graph panel: live character, clips to drag in, parameters as controls, blend space plane, copy and paste, undo, running nodes lit up in Play
- [x] Sequencer: `.mktsequence` files with tracks for actors, cameras, clips, sound, events, subtitles and any property, sections with eases, curves, recording from Play, and rendering to video; demo Short Film
- [x] Camera director: cameras with priorities and blends, for play and cutscenes alike
- [x] Rigs (`.mktrig`) with a Rig panel: named goals and chains, solvers for limbs, looking, feet on uneven ground, body and long chains; a person's skeleton sets itself up. Goals follow actors from the Inspector or scripts
- [x] Retargeting: a graph plays its clips on characters with another skeleton
- [x] Demo Character Lab
- [x] Skeleton/debug visualization
- [ ] Complete bone/armature visualization in the editor, including per-rig visibility for split skeletons, beyond the existing skeleton debug view
- [ ] Improve animation-to-mesh binding and animator-based playback/control workflows
- [ ] Morph targets/blend shapes

## Scripting and input

- [x] Lua scripting through Luau 0.751: optional types checked against the engine's API before Play, a time limit that ends endless loops, native code for scripts that ask for it (`--!native`), `.lua` and `.luau` files; demo Lua Lab
- [x] C# scripting through .NET
- [x] Shared scripting system with language-specific creation/loading services
- [x] Native scene, entity and input bindings
- [x] GLM-backed math bindings, including the C# native bridge
- [x] C# source compilation, file-change monitoring and compiler diagnostics
- [x] Game-level C# projects and Visual Studio solutions, project-reference builds on Play, and Visual Studio/VS Code project opening
- [x] Script lifecycle integration with scene playback
- [x] Fly-camera and first-person C# examples
- [x] Native C++ engine/application development
- [x] Keyboard, mouse and clipboard input
- [x] Native C++ scripting with hot reload
- [ ] Complete gamepad/controller input API
- [ ] Input action maps and rebinding UI

## Physics

- [x] Jolt-based 3D physics
- [x] Scene-owned physics worlds and simulation controls
- [x] Static, kinematic and dynamic rigid bodies
- [x] Mass, friction, restitution and linear/angular velocity controls (inertia calculated from collider geometry)
- [x] World gravity, gravity presets and per-body gravity enable/disable
- [x] Automatic sleeping and activation on relevant edits or vehicle input
- [x] Linear-cast continuous collision detection (no per-body mode selector)
- [x] Box, sphere and capsule colliders with dimensions, offsets and trigger settings
- [x] Convex mesh colliders for moving bodies and static triangle-mesh colliders
- [x] Collider scaling/offsets and a vehicle-specific vertical center-of-mass offset
- [x] Trigger sensors without physical contact response
- [x] Native contact enter/exit event queue (per-subshape events; no script dispatch or stay events)
- [x] Moving/static collision layers and bridge-neighbor collision filtering
- [x] Distance constraints for bridge segments (no general joint component)
- [x] Four-wheel vehicles with front-wheel/AWD drive, ray/cylinder-tested suspension, front steering, braking, rear handbrake and wheel visuals (EXPERIMENTAL)
- [x] Shared vehicle suspension settings, anti-roll bars and serialized inspector settings
- [x] Jolt engine, automatic gearbox, clutch, differential and tire simulation (most detailed settings use Jolt defaults)
- [x] Vehicle Driving test scene with WASD controls, a mouse-controlled orbit camera, suspension bumps and a constrained bridge
- [x] Multithreaded physics simulation through Jolt's job thread pool
- [x] Physics debug rendering with body wireframes, activity colors and constraint/limit/reference-frame views
- [ ] Gameplay APIs for applying forces, impulses and torques
- [ ] Advanced rigid-body tuning: damping, custom inertia, allowed motion axes and sleep thresholds
- [ ] Kinematic target-over-time movement (velocity controls exist; transform edits currently set poses directly)
- [ ] Dedicated cylinder, tapered-shape and plane collider components
- [ ] Compound collider authoring (multiple collider components do not combine into one body shape)
- [x] Height-field terrain colliders that follow sculpting and holes, updating only the region that changed
- [ ] General collider hierarchies and full center-of-mass editing
- [ ] Script collision/trigger callbacks, stay events and entity-pair contact aggregation
- [ ] User-defined collision layers, collision matrices and collision-group authoring
- [ ] General physics raycast API (vehicle casts are internal; the general RayCast class is a scaffold)
- [ ] General shape-sweep API and a vehicle sphere-cast option (vehicle cylinder casts are available)
- [ ] Point/shape overlap and broadphase query APIs
- [ ] Reusable distance-joint components and spring controls (bridge-specific distance links exist)
- [ ] Fixed, point, hinge, slider, cone, swing-twist and 6-DOF joint components and authoring tools
- [ ] Gear, rack-and-pinion, pulley and path constraints
- [ ] Joint motors and drive-target APIs
- [ ] Rigid-body and virtual character controllers with dedicated authoring workflows
- [x] Ragdolls from the rig: animated, powered (physics follows the animation, strength per body part) or limp, and getting up with the closest clip; script class `Ragdoll`
- [ ] Arbitrary vehicle wheel layouts and per-wheel dimensions, suspension and alignment settings
- [ ] Detailed engine, gearbox, clutch, differential and tire tuning, plus manual shifting
- [ ] Motorcycle and tracked-vehicle integration
- [ ] Soft-body simulation, mesh binding and constraint authoring
- [ ] Cloth simulation and authoring workflow
- [ ] Jolt GPU strand-hair simulation and rendering integration
- [x] Rigid-body buoyancy on the rendered waves, with a river's current
- [ ] Wind simulation
- [x] A second engine, Box3D, chosen per scene, with positions in double precision, recording and exact replay (EXPERIMENTAL)
- [x] Destruction: meshes cut into pieces in the editor, that break from hits, blasts and their own weight; demo Demolition

## Audio

- [x] Audio playback through miniaudio
- [x] Scene audio sources and listeners
- [x] Spatial audio and distance attenuation
- [x] Steam Audio HRTF headphone spatialization for 3D sources; stereo bypass for 2D audio
- [x] Volume, pitch, looping, mute and Doppler controls
- [x] Audio mixer with master gain, per-source gain/mute, playback and 2D/3D controls
- [x] Audio source inspector with playback and spatial settings; live voice monitoring
- [ ] Audio bus routing and effects editor
- [ ] Audio occlusion, reverb zones and acoustic simulation

## Video

- [x] H.264 and AAC playback from MP4 files on meshes, with video materials (looks, colour, crop, emission or base colour)
- [x] Camera captures on meshes, shown through the same video materials, with a script class ( `CameraCapture` )
- [x] Recording to MP4 (H.264 and AAC) on Vulkan and Direct3D 12: the Game view's record button, the `Recorder` script class, path-traced sequences; demo Security Room
- [ ] HEVC and AV1

## Assets

- [x] glTF/GLB import through fastgltf and additional formats through Assimp
- [x] Shared bounded import/compression workers, unique texture loading, shared mesh geometry and batched model uploads
- [x] Incremental queued model entity creation and asynchronous model preview preparation
- [x] Procedural mesh creation
- [x] Packed mesh attributes and shared geometry allocation
- [x] Texture, model, font, audio and script asset loading
- [x] Asset caches and content-browser previews
- [x] HDR environment import and cubemap generation
- [x] Texture compression by what a texture means: BC7 for color, BC5 for normals, BC4 for masks, BC6H for HDR
- [x] BC6H unsigned compression for supported HDR texture imports
- [x] KTX2 texture cache serialization and compressed GPU uploads
- [x] Compressed-source detection by file signature for supported KTX2 inputs
- [x] Project YAML compression toggle shared by editor and runtime
- [x] Parallel block compression with configurable worker count
- [x] Texture compression benchmark/debug layer
- [ ] Complete the asset HDR image processor: load an equirectangular HDR image from a file path and project it onto six cubemap faces (initial implementation reference: [ivarout/HdriToCubemap](https://github.com/ivarout/HdriToCubemap)).
- [x] Quick, balanced and best texture compression; packaged games get the best
- [x] Textures cooked with all of their mips
- [ ] General KTX2 cubemap/array, supercompression and Basis transcoding support
- [ ] Native compressed DDS upload preservation through the import/cache path
- [x] Initial asynchronous model residency requests, bounded import scheduling, pending scene roots and unused-model cache eviction
- [x] Textures streamed by what the picture needs, within a memory limit

## Networking

- [x] Asio-based TCP/UDP sockets and client/server building blocks
- [x] HTTP/HTTPS utilities with OpenSSL support
- [x] GameNetworkingSockets 1.6.0 exposed through the Networking module
- [x] Direct access to GameNetworkingSockets connections/messages (application-owned initialization, callbacks and shutdown)
- [x] Games for up to 16 players: the server decides, over addresses or the local network, with or without a window; demo Arena
- [x] Actors that travel, properties and script fields that follow by marking them, and calls to the server or to players, in C#, Lua and C++
- [x] Prediction of your own character, smooth movement of the others, and hits judged by what the shooter saw
- [x] Several players in the editor with *Play with*, with delay and loss to test, and a Network panel
- [ ] Matchmaking/lobbies and application-provided P2P signaling
- [ ] Steamworks integration (GameNetworkingSockets alone does not provide this)

## Runtime, platforms and diagnostics

- [x] Standalone runtime application with `game.yaml` configuration
- [x] Command-line game packaging/staging (validates project assets and relocates scene references)
- [x] Modular application configuration through CMake
- [x] Windows build presets, including RelWithDebInfo for profiling
- [x] Linux build configuration and Vulkan path (platform validation ongoing)
- [x] vcpkg manifest and FetchContent dependency providers
- [x] Task-based background work through Taskflow
- [x] Logging, assertions, file utilities and file watching
- [x] Custom memory allocators and reference-counted resources
- [x] CPU instrumentation and optional Tracy profiling
- [x] GPU profiler: an overlay on the picture and a window with a timeline per queue, history, and before and after; RenderDoc, PIX and Nsight started from the editor
- [x] Frame-graph statistics and pass visualization
- [x] Frustum, cascade, physics and depth-of-field debug views
- [ ] Editor game-export wizard and complete shipping/deployment workflow
- [ ] macOS/Metal support
- [ ] Mobile and console platforms

## Known issues and limitations

- **Window controls:** minimizing and maximizing the window are currently not working.
- **Depth of field:** foreground/silhouette leakage has been reported. The effect remains experimental; a complete fix has not been verified.
- **Barrier allocations:** local Vulkan barrier vectors can exceed their inline capacity and allocate. Disabling overflow is not a fix unless every batch is guaranteed to fit.
- **Large scenes:** slot retirement and other per-entity CPU work still warrant profiling even after the geometry-cache and redundant-initialization improvements.
- **Camera captures:** each component owns a complete renderer, so a capture costs a whole view of the scene at its frame rate. A screen in its own picture shows the picture before. Inspector renderer-configuration options remain drafts.
- **Video recording:** needs an H.264 encoder on the GPU ( `device_feature_video_encoding` ); without one only the EXR output of Sequence Render is available. H.264 is the only codec.
- **Texture cache:** currently accepts single-level 2D KTX2 with supported formats and no supercompression. Unsupported HDR values/alpha use an uncompressed fallback; BC6H does not store alpha.
- **Particles:** CPU simulation is the default; optional GPU compute simulation supports up to 256 emitters and 65,536 reserved particle slots per view. Switching backends or rebuilding the GPU frame graph restarts GPU particles; GPU live/dropped counts are not read back. Particles are raster-only, are not interleaved with transparent meshes and are not included in the existing bloom/DoF chain.
- **Feature parity:** an RHI type, dependency or empty pass does not imply a complete feature on every backend. Experimental rendering paths still need scene/device coverage.
- **D3D11 and OpenGL:** These two graphics APIs are currently in an experimental state as they do not play well with how the framegraph is designed, they only have the corresponding backend RHI implementations and do not render anything through the framegraph.


## Planned for future Development

- **Android Support:**: Support for Android.
