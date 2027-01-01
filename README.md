# Mikoto Engine

[![Windows](https://github.com/kateBea/Mikoto/actions/workflows/windows.yml/badge.svg?branch=develop)](https://github.com/kateBea/Mikoto/actions/workflows/windows.yml)
[![Linux](https://github.com/kateBea/Mikoto/actions/workflows/linux.yml/badge.svg?branch=develop)](https://github.com/kateBea/Mikoto/actions/workflows/linux.yml)
[![C++26](https://img.shields.io/badge/C%2B%2B-26-00599C?logo=cplusplus&logoColor=white)](CMakeLists.txt)
[![Vulkan](https://img.shields.io/badge/API-Vulkan-AC162C?logo=vulkan&logoColor=white)](https://www.vulkan.org/)
[![Direct3D 12](https://img.shields.io/badge/API-Direct3D%2012-0078D4)](https://learn.microsoft.com/en-us/windows/win32/direct3d12/direct3d-12-graphics)
[![CodeFactor](https://www.codefactor.io/repository/github/katebea/mikoto/badge)](https://www.codefactor.io/repository/github/katebea/mikoto)
[![License](https://img.shields.io/badge/license-Apache%202.0-blue)](LICENSE)

![Mikoto branding](Mikoto-Editor/Resources/Branding/Mikoto_Branding02/Exports/Mikoto%20Horizontal%20Dark.png)

Mikoto is open-source engine I have been working on since 2022. The project was started after I finished my first renderer following the [LearnOpenGL](https://learnopengl.com/) set of articles.

It written in C++26 and serves as foundation for me to keep exploring graphics programming techniques and software architecture and development. It supports Vulkan and Direct3D 12 as part of the rendering backend
through an RHI layer (Render Hardware Interface). Support for OpenGL and D3D11 is experimental and not any close to what Vulkan and D3D12 have to offer.

The renderer is mostly GPU driven. Compute passes decide what is visible, opaque surfaces are shaded once per pixel from a visibility buffer. The same scene can also be path traced
on GPUs with hardware ray tracing. [The Renderer](#the-renderer) section explains step by step how a frame comes together, it's a bit of a frame overview followed by some reference resources, many others were used and listed in code,
mnost relevant ones were linked here.

![Mikoto editor](Resources/Screenshots/img53.png)

<details>
<summary>More screenshots</summary>

![Mikoto example](Resources/Screenshots/img35.png)
![Mikoto example](Resources/Screenshots/img42.png)
![Mikoto example](Resources/Screenshots/img41.png)
![Mikoto example](Resources/Screenshots/img40.png)
![Mikoto example](Resources/Screenshots/img39.png)
![Mikoto example](Resources/Screenshots/img38.png)
![Mikoto example](Resources/Screenshots/img37.png)
![Mikoto example](Resources/Screenshots/img36.png)
![Mikoto example](Resources/Screenshots/img48.png)
![Mikoto example](Resources/Screenshots/img44.png)
![Mikoto example](Resources/Screenshots/img24.png)
![Mikoto example](Resources/Screenshots/img22.png)
![Mikoto example](Resources/Screenshots/img21.png)
![Mikoto example](Resources/Screenshots/img19.png)
![Mikoto example](Resources/Screenshots/img18.png)

</details>

## Features

Some of the features availables include:

**Engine systems**

* **Entity Component System:** Scene and game object management with [skypjack/entt](https://github.com/skypjack/entt).
* **3D Model Loading:** glTF support through [spnda/fastgltf](https://github.com/spnda/fastgltf), with [assimp/assimp](https://github.com/assimp/assimp) used for support for other formats.
* **Image Loading:** Texture and image loading through [nothings/stb](https://github.com/nothings/stb), with KTX texture support through [KhronosGroup/KTX-Software](https://github.com/KhronosGroup/KTX-Software).
* **HDR & Environment Maps:** HDR image loading also with `stb_image`, with equirectangular-to-cubemap conversion.
* **Physics:** Rigid-body physics, collision handling, and vehicle constraint with [jrouwe/JoltPhysics](https://github.com/jrouwe/JoltPhysics).
* **Audio:** Audio playback and mixing through [mackron/miniaudio](https://github.com/mackron/miniaudio), with spatial audio through [ValveSoftware/steam-audio](https://github.com/ValveSoftware/steam-audio).
* **Scripting:** Lua scripting through [Luau](https://github.com/luau-lang/luau), C# scripting through .NET hosting, and native C++ scripts.
* **Skeletal Animation:** Animation graphs, layers, blend spaces, rigs with goals, retargeting and powered ragdolls, on [guillaumeblanc/ozz-animation](https://github.com/guillaumeblanc/ozz-animation).
* **Runtime Canvas UI:** Hierarchical canvas widgets with buttons, toggles, sliders, sprites, and text, including input handling.
* **Video Playback:** Experimental H.264 playback through Vulkan Video, with MP4 demuxing through [lieff/minimp4](https://github.com/lieff/minimp4) and synchronized audio playback.
* **Video Recording:** The Game view record to MP4 files (H.264 and AAC) with support from GPU's video encoder, on Vulkan and Direct3D 12.

**Rendering**

* **Vulkan & Direct3D 12:** Rendering backends behind a shared RHI and frame graph. Support for OpenGL and D3D11 is experimental yet as they do not fit well with the core design of the frame graph.
* **Shader Compilation & Caching:** [shader-slang/slang](https://github.com/shader-slang/slang) compilation with a shader-library cache for compiled SPIR-V and DXIL.
* **Clustered Forward+:** Physically based shading with clustered lighting, light culling, instancing, and GPU indirect drawing.
* **Ray Tracing & Path Tracing:** Hardware ray-traced shadows, reflections, GI, and AO, plus progressive path tracing with temporal accumulation and depth of field, with reference from [PBRT](https://pbr-book.org/4ed/).
* **Lighting & Shadows:** Point, spot, and directional lights, cascaded shadows, optional raster soft shadows, and path-traced mesh and rectangular area lights.
* **Material Models:** Metallic/roughness PBR, dielectric and conductor materials, and subsurface scattering, with editable optical properties.
* **Height Mapping:** Bump, parallax, and displacement mapping with material controls.
* **HDR & Atmospheric Scattering:** HDR rendering, image-based lighting, skyboxes, and experimental atmospheric scattering with aerial perspective.
* **Post Processing:** Bloom, tone mapping, SSAO, depth of field, vignette, film grain, and composable post-process materials.
* **Terrain:** A height field with GPU level of detail, a landscape mode with sculpt, stamp, erosion and paint brushes, edit layers for roads and river beds, eight blended material layers with relief, holes, and grass generated on the GPU.
* **Water:** An FFT ocean with sea states, lasting foam and spray, rivers along splines with a baked flow and falls, dry areas for hulls and rooms, buoyancy, and an underwater view.
* **Particles:** Configurable emitters with CPU or experimental GPU simulation, playback controls, and reusable particle assets.
* **Infinite Grid:** Procedural editor/world grid.
* **Text Rendering:** Text drawn from its curves with Slug through [AlphaPixel/slughorn](https://github.com/AlphaPixel/slughorn), sharp at any size, with outlines, shadows and glow; world text with shadows and 3D letters; fallback fonts, variable weights and colour emoji.

**Editor**

* **ImGui Integration:** Dockable editor panels through [ocornut/imgui](https://github.com/ocornut/imgui), with separate Scene and Game views and play/pause/simulation controls. The engine draws it with its own frame graph and shaders on every graphics API.
* **Transform Gizmos:** Move, rotate, and scale tools through [CedricGuillemet/ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo), with smooth camera transitions and orbit/free-fly navigation.
* **Viewport Selection & Drag-and-Drop:** Object picking, visible rectangle selection, and texture/material drops onto scene meshes or environments.
* **Asset & Material Tools:** Content browser thumbnails, material previews and persistence, prefab workflows, and asset hot reloading.
* **Animation & Debug Views:** Animation graph and timeline tools, armature overlays, and rendering debug views including SSAO.
* **Profiling:** Performance plots through [epezent/implot](https://github.com/epezent/implot) and optional CPU/GPU profiling through [wolfpld/tracy](https://github.com/wolfpld/tracy).

For a complete list of third-party libraries and how they are used throughout the engine, see the **[Third-Party Libraries](THIRD_PARTY.md)** page. See [FEATURE.md](FEATURE.md) for the detailed feature checklist and roadmap.

## The Renderer

The GPU decides what a frame shows and which triangles that takes. The CPU says what changed in the world since the last frame, and records the same few draws no matter how many objects there are.

This section describes the renderer on Vulkan and Direct3D 12. OpenGL and Direct3D 11 have a simpler one of their own, and [FEATURE.md](FEATURE.md#graphics-apis) says what it covers.

### Frame Graph

Every pass is a node of the frame graph. A pass declares which textures and buffers it reads and writes, and at which stage, but it never places a barrier. From these declarations the graph finds the dependencies between the passes and drops the ones whose results nobody uses. Each remaining pass moves to the earliest place its dependencies allow, so that independent passes stand together and share their barriers, and several passes in a row that read the same resource only wait once.

The graph also decides where things live and where they run. Textures that are never needed at the same time are placed into the same memory. Suitable compute passes, such as ambient occlusion, move to the compute queue, where they overlap with graphics work.

Resources are bindless. Textures and buffers lie in one descriptor table per device, and shaders reach most buffers by their address. A resource stays alive until no command list that could still name it is running on the GPU.

Work that belongs to the world and not to a camera has a graph of its own. It runs once per frame ahead of the views, even if the editor shows the same world in three of them.

References: [Rendering acyclic graph, Godot Engine](https://godotengine.org/article/rendering-acyclic-graph/), [Practical and efficient render graphs, Ipotrick](https://ipotrick.github.io/site/blogs/practical-efficient-rendergraphs/)

### GPU Scene

The renderer keeps its "own copy" of the scene, flattened into a few buffers that all views of a world share. An actor's mesh takes a slot in it and keeps that slot. When the actor moves or its material changes, only that record is uploaded.

All meshes share growing buffers for vertex attributes, indices and meshlets. A mesh record holds the offsets into them, so there are no vertex buffers to bind. An instance record then says which mesh and material an object uses, together with its bounds, its flags, and its transform of this frame and of the last one. Materials have one record each, with the indices of their textures. Up to 64 instances that stand near each other form a partition with one box around them, which gives culling something coarse to start with.

Characters, cloth and displaced surfaces are deformed once per frame in compute. The result goes into a cache that depth, shadows, shading and ray tracing all read, so none of them repeats the skinning. The cache also keeps the previous positions, which gives moving characters correct motion vectors.

### Levels of Detail

When a model is imported, [meshoptimizer](https://github.com/zeux/meshoptimizer) makes its levels of detail. It takes normals and texture coordinates into account, not only the shape, and each level stores how far it is off from the original. The far end of the chain can be an impostor. That is a card with 16 x 16 photos of the model from all around, stored with normals and height, so that it is lit like the model it replaces.

#### Virtual Geometry

Dense meshes can use virtual geometry instead of a chain of levels. It is still experimental. On import, the mesh is cut into clusters of up to 128 triangles, and clusters that lie next to each other are gathered into groups. Each group is then simplified as a whole while its border stays locked, so that no cracks open between two groups that later use different levels. The result is cut into new clusters, and the whole process repeats until nothing is left to simplify. Simplifying fails for some shapes, such as the loose leaves of a tree. There, the distant levels are built from voxels. Plants that repeat the same twig or leaf many times store it only once, as a building block.

The groups are written to the cooked file one by one, so that each can be loaded alone. At runtime the GPU asks for the groups it needs, and worker threads read them from disk. A group is only loaded together with the coarser groups above it. If one is missing, its coarser version is drawn until it arrives, so a slow disk costs sharpness and never leaves a hole.

References: [Nanite: A Deep Dive, B. Karis](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf), [clusterlod.h, A. Kapoulkine](https://github.com/zeux/meshoptimizer/blob/master/demo/clusterlod.h), [Octahedral impostors, R. Brucks](https://shaderbits.com/blog/octahedral-impostors)

### GPU Culling

Culling goes from coarse to fine: partitions first, then the instances of those that are left, then clusters. An instance also gets its level of detail here, which is the coarsest one whose error stays under one pixel on the screen. It changes to a coarser level a little later than to a finer one, so a camera that sways doesn't make it flicker.

What is hidden has to be found in two steps, because the depth of this frame doesn't exist yet when the frame begins. The first step draws the instances that are inside the frustum and were visible in the last frame. A depth pyramid (Hi-Z) is built from the result, and all instances are tested against it. The second step draws those that passed the test and weren't drawn before, so something that comes out from behind a wall shows up in the same frame.

Visible instances are written into indexed indirect draws, one for each mesh and level, together with the number of draws. Where mesh shaders are available, meshlets are culled as well before they are drawn. Shadow maps and reflection captures use the same culling with their own frustums.

Virtual geometry walks its hierarchy in the same two steps. A branch is skipped if it is out of view, hidden, or if a coarser group is good enough. Clusters whose triangles are only a few pixels large can go to a rasterizer in a compute shader. That is optional and off by default.

References: [Two-pass occlusion culling, vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md)

### Visibility Buffer

Opaque and alpha-tested geometry is drawn into a visibility buffer. It stores depth and two 32-bit numbers per pixel, one for the instance and one for the triangle. For virtual geometry, the second number holds the group, the cluster and the triangle within it. The pixel shader does next to nothing, so overdraw is cheap, and materials are only evaluated for what is seen in the end.

A compute pass then turns each pixel back into a surface. It reads the two numbers, fetches the mesh record and the three vertices, and transforms them exactly as the draw did. From the transformed triangle it works out the barycentric coordinates of the pixel and their derivatives. With these it interpolates the attributes and samples the textures at the right mip level, and decals and weather are applied on top.

The finished surface is packed into 16 bytes, which hold base color, metalness, normal, roughness, specular, index of refraction, occlusion, shading model and emission. Materials with a coat, fuzz, an anisotropic highlight or a stylized look don't fit into that. Their extra values go into a separate buffer that holds only the pixels that need it.

The same pass writes the distance and the normals that ambient occlusion and reflections read. A small extra pass looks at one pixel in sixteen and notes how large its textures would have to be. Texture streaming loads and drops mip levels by that.

References: [The Visibility Buffer, C. Burns and W. Hunt](https://jcgt.org/published/0002/02/04/), [Deferred Attribute Interpolation, C. Schied and C. Dachsbacher](https://cg.ivd.kit.edu/publications/2015/dais/DAIS.pdf)

### Clustered Lighting

The view is divided into tiles of 64 pixels and 32 slices in depth. Compute passes write into each cluster which lights, decals and reflection probes touch it. They run twice over the same code. The first run counts, then each cluster gets its place in one shared list, and the second run fills it, so there is no fixed limit of lights per cluster.

Everything that needs light reads this grid: meshes, terrain, grass, hair, water, fog and particles. A pixel only pays for the lights that can reach it.

References: [Cull that cone, B. Wronski](https://bartwronski.com/2017/04/13/cull-that-cone/)

### Shadows

The sun has cascaded shadow maps. The far cascades keep what stands still from frame to frame. When the camera moves, only the strip that came into view is drawn again, and moving objects are drawn on top. At high quality the filter treats the sun as a disk, so shadows are sharp where they begin and get softer with distance. A short walk through the depth buffer adds the small contact shadows that no map can hold.

All other lights share one atlas. A light gets a tile of 64 to 2,048 texels, depending on how much of the picture it lights. If the atlas is full, all tiles shrink, and the least important lights go without a shadow.

Virtual shadow maps can replace the cascades, which is experimental. The sun then has twelve maps of 16,384 x 16,384 texels, divided into pages of 128. Only pages that some pixel reads exist, and they stay until something in them moves.

With ray tracing, shadows can come from one ray per pixel for each light, and a denoiser smooths them afterwards. That gets expensive with many lamps. A scene with thousands of them can instead let each pixel try a few, reuse what its neighbors and the last frames found, and trace a single ray to the lamp that won (ReSTIR DI). Every lamp then casts a shadow for the price of one. This is experimental as well.

References: [Percentage-Closer Soft Shadows, R. Fernando](https://developer.download.nvidia.com/shaderlibrary/docs/shadow_PCSS.pdf), [Virtual Shadow Maps, Unreal Engine](https://dev.epicgames.com/documentation/unreal-engine/virtual-shadow-maps-in-unreal-engine), [RTXDI, NVIDIA](https://github.com/NVIDIA-RTX/RTXDI)

### Indirect Light

Light that arrives from around a point is answered by one function that all materials share, with three methods behind it to choose from. The simplest takes only the light of the sky or the environment map. The second reads light that was baked into volumes of probes, where the part that comes directly from the sky still follows the time of day.

The third method is ray traced. By default, one pixel of four sends a ray and the others take their light from it. The best quality traces every pixel, and the fastest one traces none for the picture and reads a small volume of light around the camera instead. Pixels reuse what their neighbors and the last frame found (ReSTIR GI). Where a ray ends, the light is looked up in a cache in world space instead of being traced further. Glass, fog, hair and grass get bounced light as well, from the volume around the camera.

Ambient occlusion comes from the depth buffer, with CORTAO by default, or GTAO or SSAO. Reflections come from probes and are refined in screen space or with rays.

References: [CORTAO, Carbon Engine](https://github.com/carbonengine/CORTAO), [Spatial Hash Radiance Cache, NVIDIA](https://github.com/NVIDIAGameWorks/Spatial-Hash-Radiance-Cache), [Global illumination overview, kajiya](https://github.com/EmbarkStudios/kajiya/blob/main/docs/gi-overview.md)

### Shading

The screen is sorted into tiles of 8 x 8 pixels by the kinds of surfaces they show: everyday, layered, stylized or anime. Each kind has its own compute shader that runs only on its own tiles, so a wall doesn't pay for the car paint beside it. Surfaces follow [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/), in the raster renderer as well as in the path tracer.

Skin gets one more step. The light it received is kept without the color of the skin, spread over a small distance, and multiplied by the color afterwards, so that pores stay sharp.

Where a tile shows an even surface and its light hardly changes, one pixel of four can be lit for all of them. Each pixel keeps its own color, so textures stay sharp. That is experimental and off by default.

There is a forward path as well, which shades meshes while they are drawn. MSAA needs it, because only the rasterizer knows each sample of an edge.

References: [Adaptive shading, NVIDIA](https://www.nvidia.com/en-us/geforce/news/nvidia-adaptive-shading-a-deep-dive)

#### Stylized Surfaces

Not everything has to look real. Toon and cel materials light a surface in steps, and characters can have an anime look. There, one crisp edge divides light from tinted shade. A face is lit as a whole, by the direction of the head or by a painted map, so that nose and brows don't draw shadows across it. Outlines and the light along the edges are added to the finished picture. The path tracer shows the same look to the camera and in mirrors, while all other light that hits the character sees an ordinary surface.

References: [URP Simple Genshin Shaders, NoiRC256](https://github.com/NoiRC256/URPSimpleGenshinShaders)

### Hair

Hair and fur are made of strands. Every frame, a compute pass moves a few guide strands with gravity, wind and the character, and the other strands follow them. Light is worked out once for each point of a strand and not for each pixel, because strands lie on top of each other many times but change slowly along their length. They are never sorted. Each strand is blended with a weight that depends on how much of a pixel it covers and how far away it is, or through the voxel grid described below, together with glass and particles. Far away, fewer and wider strands are drawn, and in the end cards.

References: [Physically Based Hair Shading in Unreal, B. Karis](https://blog.selfshadow.com/publications/s2016-shading-course/karis/s2016_pbs_epic_hair.pdf), [Strand-based Hair Rendering in Frostbite, S. Tafuri](https://www.advances.realtimerendering.com/s2019/hair_presentation_final.pdf), [Weighted Blended Order-Independent Transparency, M. McGuire and L. Bavoil](https://jcgt.org/published/0002/02/09/), [Fast Simulation of Inextensible Hair and Fur, M. Mueller et al.](https://matthias-research.github.io/pages/publications/FTLHairFur.pdf)

### Sky, Air and Transparency

After the opaque surfaces, the rest of the scene is added in a fixed order. Terrain and grass come first. In the default path, terrain takes part in the packed surface and is lit with the meshes. The sky and the atmosphere follow, read from precomputed scattering tables.

Fog and smoke fill a grid of cells in front of the camera. All fog in a cell is added up first and lit after that, so overlapping volumes cost little. Clouds are drawn next, and then water, which reads the picture so far for its refraction. Glass, rain, snow and particles come last, and each of them asks the fog grid how much air lies in front of it.

Transparent surfaces are sorted back to front by default. They can also be composited in any order with a voxel grid that stores how much light gets through (AVBOIT).

References: [Volumetric fog, B. Wronski](https://bartwronski.com/wp-content/uploads/2014/08/bwronski_volumetric_fog_siggraph2014.pdf)

### Path Tracing

On GPUs with ray tracing, a view can be path traced. It uses the same scene, materials and lights, and it traces terrain, water, hair and fog as well. The picture gathers samples for as long as nothing moves, which makes it the reference for the raster renderer. The path tracer runs as a ray tracing pipeline or as a compute shader with ray queries, and both are built from the same code. It can also follow wavelengths instead of RGB, so that glass splits light into its colors.

For real time, one path per pixel is traced and then denoised. ReSTIR lets pixels share good light samples and paths with their neighbors and with the last frame, so that the denoiser has more to work with. Along with the light, the tracer writes guides that tell the denoiser what it is looking at: albedo, normal, roughness, depth and motion. DLSS Ray Reconstruction then cleans the picture where it is available, otherwise NRD. For a still picture there is also OIDN.

References: [Physically Based Rendering, 4th edition](https://pbr-book.org/4ed/), [Real-Time Denoisers, NVIDIA](https://github.com/NVIDIA-RTX/NRD)

### Post Processing

#### Anti-Aliasing

TAA is the default. The camera moves by a part of a pixel every frame, and the last picture is moved along with what it shows and blended with the new one. Colors that don't fit their neighborhood are pulled in, and pixels that just came into view start over. It runs before the lens effects, so they get a steady picture. DLAA, SMAA and MSAA are the alternatives.

References: [A Survey of Temporal Antialiasing Techniques, L. Yang et al.](https://research.nvidia.com/labs/rtr/publication/yang2020survey)

#### Depth of Field and Motion Blur

Both work on linear light. The camera can focus by itself. It then takes the median distance of 32 points around the focus point, which is always the distance of something that is really there.

#### Bloom

The picture is scaled down in steps with a 13-tap filter and back up again. By default it acts like a lens. Every pixel gives away 4 % of its light to its surroundings, so there is no threshold to tune. A glow with a threshold can be chosen as a style.

#### Exposure

A compute pass sorts the brightness of the picture into a histogram with 256 bins, and uses the part between 40 % and 95 %, so that dark corners and bright lamps don't count. A curve then says how bright such a scene should look, because a night has to stay dark. The value moves smoothly from frame to frame. On top of that, shadows and highlights can be pulled in locally with a bilateral grid.

References: [How Epic Games is handling auto exposure](https://www.unrealengine.com/tech-blog/how-epic-games-is-handling-auto-exposure-in-4-25)

#### Tone Mapping

AgX is the default for new scenes. ACES 2.0, Khronos PBR Neutral, Gran Turismo 7, Reinhard and Uncharted 2 are also available, and all of them bring middle grey to the same value. Colors can be corrected and graded on the way, for example with white balance, contrast, or lift, gamma and gain. The output is sRGB, or HDR10 on displays that support it. Vignette, post-process materials and the interface come last.

### Your Own Shaders

A project can bring its own shaders without building the engine. They are written in Slang, and scripts in C#, Luau or C++ put them to work: as materials that are drawn with the scene, as effects over the whole picture, or as passes with buffers and textures of their own. A pass says at which point of the frame it belongs, which is before the lighting, after the transparent surfaces, after the lens effects or after tone mapping. It can compute, draw, or trace rays into the scene. The frame graph treats it like any other pass, so there are no barriers to think of, and a scene without such shaders doesn't pay for them.

### Looking Inside

Most of these steps can be seen in the editor. The output views in the Renderer panel show the visibility buffer, clusters, levels of detail, shadow maps, motion and overdraw. The GPU Profiler window shows what each pass costs, on both queues. The Frame Graph panel draws the graph itself, with the picture that each pass leaves behind, the memory that passes share, and the problems it found. The output views are only built where something asks for them, so a finished game doesn't pay for them.

## Platform Support

| Platform    | Architecture | Compiler | CMake Generator      | Rendering API       |
|-------------|--------------|----------|----------------------|---------------------|
| Windows 10+ | x86_64       | MSVC     | Ninja, Visual Studio | Vulkan, Direct3D 12 |
| Linux       | x86_64       | GCC      | Ninja, Make          | Vulkan              |

OpenGL and Direct3D 11 can be selected too, but they are experiments and show only part of what the renderer can do.

GitHub Actions builds the editor and the runtime on both platforms, on Windows Server 2025 and Ubuntu 26.04, for every pull request and every push to the main branches. Other distributions and compilers may work, but they haven't been tried.

## Building

### Requirements

| Requirement | Windows                                                                | Linux                                                                                     |
|-------------|------------------------------------------------------------------------|-------------------------------------------------------------------------------------------|
| Compiler    | Visual Studio 2026                                                     | GCC 15                                                                                    |
| Build tools | CMake 3.30+, Ninja, Git, Python 3                                      | CMake 3.30+, Ninja, Git, Python 3                                                         |
| Graphics    | [Vulkan SDK](https://vulkan.lunarg.com/), current driver               | Vulkan packages, current driver                                                           |
| C# scripts  | [.NET 10 SDK](https://dotnet.microsoft.com/en-us/download/dotnet/10.0) | [.NET 10 SDK](https://learn.microsoft.com/en-us/dotnet/core/install/linux-ubuntu-install) |
| Libraries   | vcpkg, or downloaded by CMake                                          | vcpkg, or downloaded by CMake                                                             |

The .NET runtime alone isn't enough, because the editor compiles C# scripts with the SDK. The first build also downloads and compiles the third-party libraries, so it takes much longer than the ones after it.

### Windows

In the Visual Studio installer, select *Desktop development with C++*. Then open an x64 Developer PowerShell and run:

```powershell
git clone https://github.com/kateBea/Mikoto.git
cd Mikoto

cmake --preset windows-release
cmake --build --preset windows-release --parallel 4

cd build/windows-release/Mikoto-Editor
.\MikotoEditor.exe
```

### Linux

Install the packages listed in [BUILDING.md](BUILDING.md#linux), then run:

```bash
git clone https://github.com/kateBea/Mikoto.git
cd Mikoto

CC=gcc-15 CXX=g++-15 cmake --preset linux-release
cmake --build --preset linux-release --parallel 4

cd build/linux-release/Mikoto-Editor
./MikotoEditor
```

### Other Setups

For a Debug build, use `windows-debug` or `linux-debug` instead. Visual Studio and CLion can open the folder directly and use the same presets. In CLion on Windows, pick the Visual Studio toolchain with x64 architecture, since MinGW isn't supported.

The libraries come from [vcpkg](https://github.com/microsoft/vcpkg) when `VCPKG_ROOT` points to it, and CMake downloads them itself otherwise. To always let CMake do it, use the `windows-source-release` or `linux-source-release` preset. When you switch from one to the other, or change the compiler, start with a new build folder.

[BUILDING.md](BUILDING.md) has the rest: installing vcpkg, all build options, packaging a game, and where the editor saves its files.

## Configuration

The editor reads its settings from [app-config.toml](Mikoto-Editor/Resources/app-config.toml) when it starts. Edit the one in the repository, because the build copies it next to the editor. That is also where you choose the graphics API:

```toml
[renderer]
api = "vulkan" # or "d3d12", "d3d11", "opengl"
```

The same file says where the editor finds its demos, prefabs, templates and themes, so those can live on another drive. Everything about the picture itself, such as resolution, anti-aliasing and ray tracing, is in the editor's Renderer panel. Start the editor from its own folder, otherwise it won't find its resources.

## Dependencies

Mikoto stands on a lot of other people's work. [THIRD_PARTY.md](THIRD_PARTY.md) lists every library and what it does here.

Each engine module declares its own libraries in a `Dependencies.cmake` file, once for vcpkg and once for the CMake download. Versions are pinned in [vcpkg.json](vcpkg.json), and libraries that need changes to build have them in [CMake/Ports](CMake/Ports). If you add a library, add it to both ways of building.

## Repository Layout

```text
Mikoto/              the engine, one folder per module
  Resources/         shaders, fonts and basic shapes, shipped with every game
  Vendor/            third-party code that is kept in the repository
Mikoto-Editor/       the editor and its panels
  Resources/         demos, prefabs, templates, themes and icons
Mikoto-Runtime/      the player that runs and packages finished games
CMake/               build scripts, library ports and vcpkg triplets
Docs/                setup for the C++ API reference
Resources/           screenshots and a few sample models
```

## Special Thanks

The development of Mikoto has been inspired by the work of the following:

- **Joey De Vries** for the incredible [LearnOpenGL](https://learnopengl.com/) tutorials.
- **Yan Chernikov** for his insightful [YouTube videos](https://www.youtube.com/@TheCherno).
- **Cem Yuksel** for his educational [graphics programming videos](https://www.youtube.com/@cem_yuksel/videos).
- **Jason Gregory** for the book *[Game Engine Architecture](https://www.gameenginebook.com/)*.
- **Matt Pharr, Wenzel Jakob, Greg Humphreys** for *[Physically Based Rendering: From Theory to Implementation](https://www.pbr-book.org/)*.
- **Sascha Willems** for the [Vulkan examples repository](https://github.com/SaschaWillems/Vulkan).
- **Marco Castorina and Gabriel Sassone** for the Mastering Graphics Programming with Vulkan Book.


## License

Mikoto is licensed under the [Apache License 2.0](LICENSE).
