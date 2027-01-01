# Mikoto Features

Mikoto is still under  active development. This page lists what it can do today and,
section by section, what is still missing.

- [x] Implemented.
- [ ] Missing. Not automatically planned; what is next stands at the end.
- **EXPERIMENTAL**: works, but is young, off by default, or needs particular hardware.

Unless something else is said, rendering features mean Vulkan and Direct3D 12. Direct3D 11 and OpenGL have a simpler
renderer of their own; [the table](#graphics-apis) says what it covers.

**Contents**

1. [Engine](#1-engine): [scenes and worlds](#scenes-and-worlds), [physics](#physics), [destruction](#destruction),
   [animation](#animation), [sequences and cameras](#sequences-and-cameras), [scripting](#scripting), [input](#input),
   [audio](#audio), [video](#video), [multiplayer and networking](#multiplayer-and-networking),
   [game interfaces](#game-interfaces), [assets](#assets), [localization](#localization)
2. [Rendering](#2-rendering): [foundation](#foundation), [geometry](#geometry), [materials](#materials), [light](#light),
   [shadows](#shadows), [bounced light and reflections](#bounced-light-and-reflections), [ray tracing](#ray-tracing),
   [path tracing](#path-tracing), [sky, fog and weather](#sky-fog-and-weather), [water](#water),
   [landscape and grass](#landscape-and-grass), [hair, skin and eyes](#hair-skin-and-eyes), [particles](#particles),
   [decals](#decals), [text, sprites and 2D](#text-sprites-and-2d), [anti-aliasing](#anti-aliasing),
   [camera and picture](#camera-and-picture), [your own shaders](#your-own-shaders)
3. [Editor](#3-editor): [workspace](#workspace), [scene editing](#scene-editing), [assets](#asset-tools),
   [specialized editors](#specialized-editors), [playing and testing](#playing-and-testing),
   [profiling and debugging](#profiling-and-debugging), [assistants](#assistants)
4. [Runtime, platforms and tools](#4-runtime-platforms-and-tools)
5. [Known limitations](#5-known-limitations)
6. [What may come next](#6-what-may-come-next)

---

## 1. Engine

### Scenes and worlds

- [x] Entity component system (EnTT) with actors, hierarchies and world transforms
- [x] Scenes, prefabs, materials and projects as readable YAML files, with paths relative to the project
- [x] Several scenes in one world: load, add and unload them while playing, with fades and loading screens
- [x] A game layer that outlives levels: Game Instance, Game Mode, Game State and subsystems
- [x] World partition: large scenes split into cells that load by distance, with cooked cells and actors that move between them
- [x] Positions in double precision, and rendering relative to the camera, for worlds many kilometers wide
- [x] Tags, layers and layer masks per project
- [x] Prefabs whose instances stay linked to their file and keep only what differs, with prefabs inside prefabs and variants
- [x] Navigation surfaces that follow the level as it changes, path finding, and agents that avoid each other, also in 2D
- [x] Splines
- [x] World and area wind that plants, cloth, hair, water, smoke and rain share
- [x] Game settings saved per player: window, resolution, VSync, frame cap, quality presets and volumes
- [x] Saved games in slots that scripts write and read, each with a picture

Missing

- [ ] Saving a whole level with everything in it by itself
- [ ] Ways across gaps, and ground that is slower to walk on, for path finding

### Physics

- [x] Jolt for 3D, chosen by default; Box3D as a second 3D engine per scene (EXPERIMENTAL); Box2D for 2D scenes
- [x] Static, kinematic and dynamic bodies with mass, friction, bounce, damping, gravity per body, frozen
      rotation and sleeping
- [x] Box, sphere, capsule, cylinder, tapered, plane, mesh, height field and compound colliders
- [x] 2D colliders: box, circle, capsule, polygon, edge and tile map
- [x] Triggers, and collision messages with contact points, normals and relative velocity
- [x] Rays, sphere sweeps and overlaps with layer masks; a collision matrix between layers
- [x] Forces, impulses and torques from scripts
- [x] Joints: distance, fixed, point, hinge, slider, cone, swing-twist, six degrees of freedom, path, gear, rack and pinion,
      pulley, and bridge segments; limits, springs, motors and a force at which they break
- [x] Character controllers, virtual and rigid: stairs, slopes, moving platforms, pushing things
- [x] Vehicles: cars, motorcycles and tracked vehicles with engine, gearbox, differential, suspension, tires and anti-roll bars
- [x] Cloth and soft bodies
- [x] Ragdolls from an animation rig: animated, powered or limp, strength per body part, and getting up again
- [x] Buoyancy on the waves that are drawn, with currents
- [x] Continuous collision detection, and simulation on several threads
- [x] Recording and exact replay on Box3D

Missing

- [ ] PhysX: its world exists only as a start and can't run a scene
- [ ] Soft bodies, cloth, vehicles and buoyancy on Box3D
- [ ] Physics on the graphics card

### Destruction

- [x] Meshes cut into pieces in the editor, by cells, slices, bricks or a picture, in several levels
- [x] Pieces held together by bonds that break from hits, blasts and their own weight
- [x] Dust, sounds and debris that disappears again; script class `Destruction`; demo *Demolition*

### Animation

- [x] Skeletal animation through Ozz, with several skeletons per model and up to 1,024 joints each
- [x] Skinning on the graphics card, and levels of detail for characters
- [x] Animation graphs as files (`.mktanimgraph`): clips, blend spaces, additive poses, masked layers, nested state machines
- [x] Clip settings (`.mktclips`): events that scripts hear, curves, and root motion
- [x] Rigs (`.mktrig`): inverse kinematics for limbs, looking, feet on uneven ground, bodies and long chains
- [x] Retargeting to characters with another skeleton
- [x] Rigid animations from glTF and FBX
- [x] Morph targets (blend shapes) from glTF and FBX, in clips, sequences and scripts, with blinking and lip sync ready to use

Missing

- [ ] Motion matching
- [ ] Full-body inverse kinematics, and characters that keep their balance

### Sequences and cameras

- [x] Sequences (`.mktsequence`): tracks for actors, cameras, clips, sound, events, subtitles and any property, with eases and curves
- [x] Cameras with priorities and blends, for play and cutscenes alike
- [x] Spring arm: follows a target over the shoulder, avoids walls, swaps sides, aims
- [x] Camera shakes that add up, from noise, waves or keys, also from a place in the world
- [x] Tweens for scripts

Missing

- [ ] Split screen
- [ ] Camera shakes that play a recorded animation

### Scripting

- [x] C# (.NET 10), Luau and C++, with the same API in all three, modeled on Unity
- [x] Several behaviors per actor, execution order, coroutines, and `async`/`await` in C#
- [x] Reloading while the game runs, with the values of fields kept
- [x] Fields in the Inspector by attributes, references to assets, and scriptable assets (`.mktasset`)
- [x] C++ scripts with reflection macros, built in the background
- [x] Luau with optional types that are checked before Play, a time limit for endless loops, and native code
- [x] Script graphs, which run as Luau
- [x] Messages across languages, and components and behaviors added at runtime
- [x] Lines, rays, boxes and spheres drawn for debugging
- [x] A debugger for Luau in the editor, and for VS Code through the Debug Adapter Protocol: breakpoints, steps, calls and variables
- [x] Tables read from `.csv` files

Missing

- [ ] A debugger for C# and C++ inside the editor: Visual Studio attaches to it instead
- [ ] Extensions of the editor written in scripts

### Input

- [x] Keyboard, mouse, gamepads, touch screens and clipboard
- [x] Input actions per project, with an editor in Preferences
- [x] Buttons pressed, held and released, axes, fingers and pointer movement in scripts
- [x] Hiding and holding the mouse pointer, rays from the pointer into the world, and gamepad rumble
- [x] A ready-made screen in which players change their keys

### Audio

- [x] Sound sources and listeners in the scene, with distance curves, Doppler and pitch
- [x] 3D sound for headphones through Steam Audio
- [x] Mixer groups with volume and mute, low-pass and reverb by distance
- [x] Music and long files streamed; WAV, MP3 and FLAC, and AAC from videos
- [x] Music with moods that fade into each other on the beat
- [x] Echo areas: room, hall, cathedral, cave, tunnel or forest

Missing

- [ ] Sound blocked by walls, and reverb that comes from the shape of a room
- [ ] An effects chain per mixer group

### Video

- [x] H.264 video with AAC sound, decoded by the graphics card, on any mesh
- [x] Video materials: looks of real screens, crop and fit, color, brightness in nits, HDR; a screen lights its surroundings
- [x] Camera pictures on meshes (security cameras, mirrors of another place)
- [x] Recording a game or a sequence to MP4

Missing

- [ ] HEVC and AV1
- [ ] Recording on a graphics card without an H.264 encoder

### Multiplayer and networking

- [x] Games for up to 16 players over GameNetworkingSockets; the server decides
- [x] One program as server, host or client; a server needs no window, graphics card or sound card
- [x] Actors that travel, script fields marked as replicated, and calls to the server, to one player or to all
- [x] Prediction of your own character, smooth movement of the others, and hits judged by what the shooter saw
- [x] Only what is near and what has changed is sent
- [x] Finding games on the local network
- [x] TCP, UDP, HTTP and HTTPS for everything else

Missing

- [ ] Matchmaking, lobbies (there is an interface for a service of your own) and connections through routers without an open port
- [ ] Steamworks
- [ ] Moving a game to another host when the first one leaves

### Game interfaces

- [x] HTML and CSS interfaces through RmlUi, on the screen or as panels in the world: data bindings, transitions, animations,
      filters, blur, shadows and masks; reloaded when saved
- [x] Canvas with buttons, toggles, sliders, dropdowns, lists, pictures and text, made in a visual editor or from scripts
- [x] A map for the corner of the screen, and pictures that show what a camera sees
- [x] Pointer, keyboard and gamepad navigation in both
- [x] Sticks and buttons for touch screens, which input actions and scripts take for a gamepad

Missing

- [ ] A visual editor for RmlUi documents
- [ ] Blur and shadows on panels in the world

### Assets

- [x] glTF, GLB, FBX, OBJ, DAE and more; Draco and meshopt compression, instances and KTX2 textures in glTF
- [x] MaterialX import and export, OpenPBR export
- [x] Very large files imported mesh by mesh, within a memory limit (tried with NVIDIA's Zorah, 1.6 billion triangles)
- [x] Missing normals made smooth, by angle or hard
- [x] Files copied into the project on import, with everything they need
- [x] Texture compression by what a texture means: BC7, BC5, BC4 and BC6H, with ISPC or built-in encoders in three qualities, and ASTC for phones
- [x] Textures streamed by what the picture needs, within a memory limit
- [x] Cooked models, textures and animations in a cache per project, cleaned up by itself
- [x] OpenVDB for clouds and smoke, Alembic for hair, and Aseprite drawings for sprites

Missing

- [ ] USD
- [ ] DDS files used as they are, KTX2 cubemaps and arrays, and Basis textures
- [ ] Meshes made by node graphs
- [ ] A list of what an asset uses and what uses it

### Localization

- [x] Editor in English (US and UK), Spanish, Japanese and Chinese
- [x] Texts for games by key and language, with fonts for the characters of each

Missing

- [ ] A window to translate a game's texts
- [ ] Right-to-left layout in the editor

---

## 2. Rendering

### Foundation

- [x] A thin layer over the graphics APIs (RHI) that also works on its own, without the engine
- [x] Bindless resources, buffer addresses, and layouts made from compiled shaders
- [x] Frame graph: passes on graphics, compute and copy queues, automatic barriers, shared memory, and passes without work skipped
- [x] Shaders in Slang, compiled in the background and reloaded when saved; pipelines kept between starts
- [x] Clustered light grid shared by meshes, terrain, grass, hair, water, fog, glass and decals
- [x] Deferred shading with a visibility buffer, and forward shading, to choose from
- [x] Shading less often where little changes (EXPERIMENTAL)

### Graphics APIs

| | Vulkan | Direct3D 12 | Direct3D 11, OpenGL |
|---|---|---|---|
| Meshes, characters, cascaded shadows, atmosphere, text, picking, outlines | yes | yes | yes |
| Hair, baked bounced light, SMAA, bloom | yes | yes | yes |
| Sprites, tile maps, pixel art, game interfaces | yes | yes | yes |
| Fog and particles | yes | yes | simple: even or height fog without shafts, particles moved by the processor |
| Your own shaders | yes | yes | screen effects and draws, nothing that computes |
| Clouds, water, landscape, grass, decals | yes | yes | no |
| Virtual geometry, many-light shadows | yes | yes | no |
| Ray tracing and path tracing | yes | yes | no |
| Rays on clusters, structures built in parts, hair as tubes | yes | no | no |
| DLAA and DLSS Ray Reconstruction | yes | yes | no |
| OIDN | yes | no | no |
| Recording video | yes | yes | no |

OpenGL means 4.6 on desktops. OpenGL ES 3.2, which phones have, achieves similar results and can be tested on a desktop;
games for Android use it.

### Geometry

- [x] Culling and drawing decided by the graphics card, with hidden things left out
- [x] Instancing (512,000 cubes in the demo) and updates only for what has changed
- [x] Levels of detail made on import and chosen by their error on screen, or taken from the file
- [x] Trees far away as lit cards, made by a click or on import, also for parts of the world that aren't loaded
- [x] Virtual geometry (EXPERIMENTAL): clusters streamed and chosen by their error on screen, for solid, cut-out and swaying
      meshes; plants from building blocks, far crowns as voxels, small triangles drawn in compute
- [x] Mesh memory that shrinks and grows with the distance

Missing

- [ ] Virtual geometry for characters
- [ ] Tools to place and paint trees, bushes and rocks

### Materials

- [x] OpenPBR as the one material model, in raster and path tracing: coat, fuzz, thin film, anisotropy, transmission,
      subsurface, dispersion and energy compensation
- [x] Material graphs that become Slang shaders, with functions and shared parameter collections
- [x] Nodes for math, noise, textures, *Fresnel*, wind, eyes, hair and more
- [x] Materials for surfaces, particles, videos, skies, volumes and the whole picture
- [x] Bump, parallax and displacement from height maps; cut-outs, double-sided surfaces, toon and unlit looks
- [x] An anime look for characters: one crisp edge between light and tinted shade, faces lit as a whole or by a face shadow
      map, light maps, outlines, edge light, and brows and eyes seen through the hair. Path tracing shows the look too, also in
      mirrors and clear glass, there without outlines and edge light. Direct3D 11 and OpenGL have the light, the shadow and
      the tints, without head, maps and edge light
- [x] A painter for face shadow maps: the shade is drawn on the face for a few angles of the light, and saved as a texture
- [x] Order-independent transparency for glass, particles and hair together (AVBOIT)
- [x] Emission in nits, or following the exposure
- [x] Procedural checkerboards and noise

Missing

- [ ] Layers beyond those of OpenPBR, and measured materials
- [ ] MaterialX files with `<UDIM>` textures and `colorcorrect`

### Light

- [x] Directional, point, spot and area lights, in lux, lumens and nits
- [x] IES profiles, color temperature, and presets for lamps, the sun and the sky
- [x] Thousands of lamps at once, all of them with ray-traced shadows for one ray per pixel (ReSTIR, EXPERIMENTAL)
- [x] Light from the sky by an atmosphere or a picture, set in lux
- [x] Screens and glowing surfaces that light a scene, in path tracing and with ray-traced bounced light

### Shadows

- [x] Cascades for the sun, kept while nothing in reach moves; terrain casts them too
- [x] Virtual shadow maps for the sun (EXPERIMENTAL)
- [x] Shadow maps for lamps in one texture, sized by importance, area lights included
- [x] Contact shadows, and shadows that get softer the farther they fall
- [x] Ray-traced shadows with a denoiser

Missing

- [ ] Colored shadows behind stained glass in raster
- [ ] Virtual shadow maps for lamps
- [ ] Shadows cast by sprites of particles

### Bounced light and reflections

- [x] Ray-traced bounced light in the manner of Lumen, with a radiance cache, in three qualities
- [x] Baked probe volumes, which need no ray tracing
- [x] Ambient occlusion: SSAO, GTAO, CORTAO or ray-traced
- [x] Reflections in screen space or ray-traced, and reflection probes, baked or live
- [x] Sky visibility for closed rooms

Missing

- [ ] Live bounced light on graphics cards without ray tracing
- [ ] Lightmaps
- [ ] Planar reflections

### Ray tracing

- [x] Structures for meshes, characters, plants, water, terrain, grass and hair, updated only where something has changed
- [x] Opacity micromaps for leaves, and shader execution reordering
- [x] Rays that meet the clusters of virtual geometry (EXPERIMENTAL)

### Path tracing

- [x] Reference mode that builds up without bias, and a real-time mode with a denoiser
- [x] OpenPBR, volumes, clouds, smoke, hair, water and spectral rendering with dispersion
- [x] Resampling of light and paths (ReSTIR DI, GI and PT), radiance cache, path guiding and adaptive sampling
- [x] NRD, OIDN and DLSS Ray Reconstruction side by side, with a divider to compare them
- [x] Pictures in EXR with albedo, normals and depth; export of scenes to pbrt-v4
- [x] Differences measured between raster and reference (FLIP)

Missing

- [ ] Motion blur of moving things (the camera's is there)
- [ ] OIDN 3, which isn't released yet
- [ ] ACEScg as the working color space

### Sky, fog and weather

- [x] Atmosphere with aerial perspective, sky pictures and six-sided skies
- [x] Volumetric clouds with shadows, lightning, imported shapes and paths to fly through
- [x] Fog: even, by height and in local volumes, lit by every lamp, with shafts of light
- [x] Smoke, fire, steam and dust, simulated on the graphics card or played from OpenVDB
- [x] Weather: rain, snow, sand, mist and lightning, over time and from place to place; wet ground, puddles, tracks in snow, drops
      on the lens, and dry ground under roofs

Missing

- [ ] Snow that changes the shape of the ground, not only its look
- [ ] Rainbows and northern lights
- [ ] Stars and a moon with phases

### Water

- [x] Oceans from wave spectra, with foam, spray, caustics, shore waves, and sea states that blend
- [x] Rivers along splines, with falls and a flow that is simulated in the editor
- [x] Ripples and wakes from whatever moves through it
- [x] A look below the surface, and dry areas for boats and rooms under the sea
- [x] The same water in ray tracing and path tracing

Missing

- [ ] Water that fills a container and pours

### Landscape and grass

- [x] Height fields with a level of detail on the graphics card, a virtual texture, holes and up to eight layers
- [x] Relief from the layers' height maps as real geometry close to the camera
- [x] Edit layers, among them roads and river beds that follow splines
- [x] Grass from the landscape's layers: blades or your own meshes, in the wind, also in ray tracing

Missing

- [ ] Several kinds of grass on one landscape, each with a look and a place of its own
- [ ] Caves and overhangs in the landscape itself

### Hair, skin and eyes

- [x] Strands with guides, wind and physics, fur on any mesh, light scattered between strands, and shadows
- [x] Cards for far away, and Alembic import
- [x] Skin with light that spreads below its surface, also through ears
- [x] Eyes with a cornea, a deep iris and light gathering on it

Missing

- [ ] Hair on Jolt's solver
- [ ] Tools to comb and cut hair in the editor

### Particles

- [x] Effects of several emitters, on the processor or the graphics card, built from modules
- [x] Sprites, flipbooks, sprites lit from six sides, and meshes; born on the surface of a mesh or on the crests of waves
- [x] Curves over a particle's life, user parameters for scripts, and collisions with what the camera sees
- [x] Materials from the graph, bloom and depth of field

Missing

- [ ] Soft edges where a sprite meets a wall
- [ ] Collisions with the physics world
- [ ] Trails and beams
- [ ] Emitters that start other emitters

### Decals

- [x] Boxes that change color, normal, roughness, metal and emission, on meshes, terrain and glass, also in path tracing
- [x] Atlases, flipbooks, sorting, layers and fades; placed in the editor or from scripts
- [x] Decals made of a mesh, and decals with a material graph

### Text, sprites and 2D

- [x] Text drawn from its curves, sharp at any size, on the screen and in the world, with outline, shadow and glow
- [x] 3D letters with bevels
- [x] Emoji, variable fonts, fallback fonts and kerning
- [x] Sprites with sheets and animations whose frames can call scripts, orthographic cameras and 2D physics
- [x] Lit sprites and tile maps: every lamp, shadow and fog of a 3D scene reaches them, with normal maps, and 2D things can cast shadows
- [x] Pixel art: hard edges, and a camera that keeps every large pixel in place
- [x] Tile maps in several layers, with stamps, mixed tiles, edges that choose themselves, turned and moving tiles

Missing

- [ ] 2D skeletons
- [ ] Inner corners for edges that choose themselves
- [ ] Levels from LDtk and Tiled

### Anti-aliasing

- [x] TAA, DLAA, MSAA with coverage for leaves, and SMAA
- [x] Motion vectors for everything that moves

Missing

- [ ] Rendering at a lower resolution and scaling it up (DLSS, FSR, XeSS or our own)
- [ ] Generated frames

### Camera and picture

- [x] Exposure in EV: automatic, fixed, or from aperture, shutter and ISO, with a curve that keeps night dark; local exposure
- [x] Tone mapping: ACES 2.0, AgX, Gran Turismo 7, Khronos PBR Neutral, Uncharted 2 and Reinhard; HDR10 output
- [x] Depth of field with a real lens, bokeh and autofocus on a distance, an actor or a point of the picture
- [x] Bloom, motion blur, vignette, film grain, chromatic aberration and lens distortion
- [x] Color correction and grading: white balance, channel mixer, lift, gamma and gain, contrast, vibrance and saturation
- [x] Volumes that change these settings from place to place
- [x] Outlines in groups, with fades, through or behind things
- [x] Walls and trees between the camera and the hero fade away

Missing

- [ ] Lens flares and dirt on the lens
- [ ] Grading with LUT files

### Your own shaders

- [x] Compute shaders, material shaders and screen effects in Slang, without building the engine
- [x] Passes, buffers and textures of a script's own, from C#, Luau and C++

Missing

- [ ] 3D textures for them

---

## 3. Editor

### Workspace

- [x] Dockable panels, also as windows of their own on another screen, and workspaces with a layout for each kind of work
- [x] Undo and redo for everything: scenes, assets, settings, files and landscapes, with a history panel
- [x] Themes with an editor for them, among them one for color-blind people
- [x] Home window with recent projects and their pictures, demos and first steps, and a splash window that shows what is loading
- [x] Background work with progress and a way to cancel it
- [x] A question before unsaved work is lost, and automatic saving
- [x] New projects from templates, with a graphics API per project
- [x] A Git panel for changes, commits, branches, conflicts, and sending to and fetching from a server
- [x] About 80 demos, each with a guide

Missing

- [ ] A second window with another scene

### Scene editing

- [x] Viewport with move, rotate and scale handles, world and local axes, and an infinite grid
- [x] Blender's G, R and S keys with axes, planes and typed values
- [x] Snapping to the grid, to steps, to surfaces and to vertices
- [x] Selecting by a click or a rectangle, several actors at once, and what lies behind by clicking again
- [x] Hierarchy with search, filters by type, dragging and icons
- [x] Cut, copy, paste and duplicate
- [x] Inspector for every component, also for several selected actors at once
- [x] Handles for lights, colliders, decals, probes, fog, smoke, weather and splines
- [x] Views of the picture's parts: normals, depth, light grid, levels of detail, overdraw, exposure in false colors and many more

Missing

- [ ] Selecting an actor by clicking its icon in the viewport
- [ ] Modeling: only simple shapes can be made here

### Asset tools

- [x] Content browser with thumbnails, filters, search, dragging, and templates for new files
- [x] Import window with a preview of what a file costs in memory and on disk
- [x] Browsers for materials, animations and prefabs
- [x] Opening a model by itself in a project that is thrown away
- [x] Video viewer
- [x] Settings for levels of detail, far cards and virtual geometry, also for many models at once

Missing

- [ ] Tidying up references when files are moved outside the editor

### Specialized editors

- [x] Material graph, material functions and parameter collections, with a live preview
- [x] Particles
- [x] Animation graph, clip settings and rig
- [x] Sequencer with a curve editor, auto key and recording from Play
- [x] Landscape: sculpting, erosion, painting, layers, import and export of height maps
- [x] Water, with a wave profile, sea states and rivers
- [x] Fracture
- [x] Prefabs, opened alone with a light and undo steps of their own
- [x] Canvas interfaces, sprite sheets, tile palettes and face shadow maps
- [x] Script graph, and a script editor with tabs, search and highlighting for C#, Luau and C++, and completion and breakpoints for Luau
- [x] Shaders, with their parameters and errors
- [x] Lighting, renderer settings, simulation settings and world partition

Missing

- [ ] Completion for C# and C++: larger changes are made in Visual Studio, VS Code or another program

### Playing and testing

- [x] Play, pause, step and simulate, in the viewport or in a Game view, with everything back as it was afterwards
- [x] Several players in one editor, with delay and lost packets to try out
- [x] Video recording, and sequences rendered to pictures or video, path-traced too
- [x] Compiler status with errors that open the right line

### Profiling and debugging

- [x] GPU profiler: an overlay on the picture and a window with a timeline per queue, history, spikes, and before and after
- [x] Stats: frame times, main and graphics memory by owner, streaming and scene
- [x] Memory recording by owner, with export
- [x] Tracy built in
- [x] Frame graph viewer with the picture after every pass, and export for Graphviz
- [x] Physics, sound and network debug views; replay of a Box3D recording
- [x] Restarting under RenderDoc, PIX or Nsight, and recording a frame
- [x] Reports after a crash of the graphics card, with the pass it happened in
- [x] Console with filters, sources and commands

### Assistants

- [x] An MCP server, so that AI agents can read and change scenes, assets, scripts and settings, each change one undo step
- [x] A panel that hosts Claude Code, Codex, Gemini CLI, OpenCode, Cursor or a program of your own
- [x] Approval per client, tokens, a read-only mode, and a switch for every tool

---

### 4. Runtime, platforms and tools

- [x] A player for finished games, configured by `game.yaml` or the command line
- [x] Packaging from the command line: scenes, scripts and textures in the best quality, as a game or as a server
- [x] A window that exports the project as a game for Windows, Linux and Android, with its icon, name and version, after it looked for what is missing
- [x] Games for Android phones and tablets as one signed `.apk`, made without Android's tools, and started on a connected phone from the editor
- [x] A log file per run, and a message when a game can't start
- [x] Windows with MSVC, and Linux with GCC; both built on every change
- [x] Dependencies through vcpkg or downloaded by CMake
- [x] Modules that can be left out of a build
- [x] Work on all processor cores through Taskflow, allocators for every purpose, and main memory counted by owner
- [x] API reference made with Doxygen, and a scripting guide

Missing

- [ ] Installers and updates
- [ ] App bundles for Google Play ( `.aab` )
- [ ] macOS, iOS and consoles
- [ ] Virtual reality
- [ ] A live connection to Blender

---

### 5. Known limitations

- **Direct3D 11 and OpenGL** are there for older machines. They draw a scene and whole 2D games, but [much is missing](#graphics-apis).
- **Linux** builds on every change and runs on Vulkan, but is tried out far less than Windows.
- **Android** is new and hardly tried out. Its player isn't in a release yet, and has to be [built once](BUILDING.md#games-for-android). C# and C++ scripts don't run there, only Luau.
- **Rays on clusters** need an NVIDIA RTX card and Vulkan. Direct3D 12 waits for Microsoft's SDK.
- **Very large scenes** are picked by a simple version of each mesh, so a click can miss fine parts.
- **Camera captures** draw the whole scene once more each, at their own resolution and frame rate.
- **The pipeline cache** of Vulkan grows and is never cleaned up.
- **Shaders of the project** make the first start of a packaged game longer, because they are compiled there.

---

### 6. What may come next

Nothing here has a date.

- [ ] Meshes made by node graphs
- [ ] Snow that deforms the ground
- [ ] Live bounced light without ray tracing
- [ ] Motion blur of moving things in path tracing
- [ ] Characters that keep their balance
- [ ] Several kinds of grass on one landscape
- [ ] A live connection to Blender
