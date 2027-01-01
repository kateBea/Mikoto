# Shader Toy

A playground in the spirit of [ShaderToy](https://www.shadertoy.com): one shader at a time fills the whole view, and a script tells it the time and where the mouse is. There is no scene and no interface, only the picture.

Press Play. The **left** and **right arrow** keys go through the toys, **R** starts one again, **Space** stops its time, and the left mouse button is ShaderToy's mouse. Change a toy's text while it runs, save it, and look.

## Stations

### Playground

Three rings of light in a handful of lines. Start here with something of your own.

### Kaleidoscope

The plane is folded like a paper star, and a fractal draws its lines into it. Drag to turn it.

### Pipes

Truchet tiles: every square holds the same two arcs, turned one way or the other, and together they become pipes that never end.

### Marbles

Rays that are followed through a formula instead of a mesh, with reflections and soft shadows. Drag to look around.

### Bulb

The Mandelbulb, a fractal in three dimensions. It is the heaviest of the toys. Drag to look around.

### Nebula

A flight through gas that is nothing but noise.

### Ink

A toy with a memory. `InkBuffer.slang` reads its own last picture through `iChannel0`, lets it flow and writes the next one; `Ink.slang` shows it on paper. Hold the left mouse button and draw.

## Write your own

1. Open `Assets/Shaders/Playground.slang` and change it, or copy it under a new name.
2. Write a `mainImage` below the line that includes `ShaderToy.slang`, just as on the website.
3. Select *Shader Toy* in the scene and add the file to *Toys*.

A toy with a buffer has a second file: `Ink.slang` has `InkBuffer.slang`, which includes `ShaderToyBuffer.slang` and belongs in *Buffers*. The pictures for `iChannel1` to `iChannel3` are chosen in the Inspector too.

`ToyInputs.slang` has the names of GLSL, so most shaders work as they are. A few lines need a change, because Slang is stricter: a constant outside a function is `static const`, a variable outside a function is `static`, two vectors are compared with `all( a == b )`, and `precision` lines go away. Cube maps, sound, the keyboard as a texture, and more than one buffer are not there.

Most shaders on ShaderToy belong to whoever wrote them, and not every license lets you use them in a game. Look at the top of the shader before you take it along. The ones here were written for this demo and have Mikoto's license.

## Files

| File | What it is |
|---|---|
| `ToyInputs.slang` | `iTime`, `iMouse`, `iResolution` and the others, and the names of GLSL |
| `ShaderToy.slang`, `ShaderToyBuffer.slang` | what calls `mainImage` for the picture and for a buffer |
| `ShaderToy.cs` | the script: it gives the shader its numbers and draws it with a `RenderPass` |

Buffers need Vulkan or Direct3D 12. With Direct3D 11 and OpenGL, *Ink* is left out, and the other toys have slightly different colors, because there the picture goes through tone mapping.
