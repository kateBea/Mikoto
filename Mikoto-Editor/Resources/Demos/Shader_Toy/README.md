# Shader Toy

A playground in the spirit of [ShaderToy](https://www.shadertoy.com): one shader at a time fills the whole view, and a script tells it the time and where the mouse is. There is no scene and no interface, only the picture.

Press Play. The **left** and **right arrow** keys go through the toys, **R** starts one again, **Space** stops its time, and the left mouse button is ShaderToy's mouse. Change a toy's text while it runs, save it, and look.

## Stations

### Playground

Three rings of light in a handful of lines. Start here with something of your own.

### Kaleidoscope

The plane is folded like a paper star, and a fractal draws its lines into it. Drag to turn it.

### Pipes

Truchet tiles: every square holds the same two arcs, turned one way or the other, and together they become pipes that never end. Drag to move them.

### Marbles

Rays that are followed through a formula instead of a mesh, with reflections and soft shadows. Drag to look around.

### Bulb

The Mandelbulb, a fractal in three dimensions. Drag to look around.

### Nebula

A flight through gas that is nothing but noise. Drag to look around.

### Ink

A toy with a memory. `InkBuffer.slang` reads its own last picture through `iChannel0`, lets it flow and writes the next one; `Ink.slang` shows it on paper. Hold the left mouse button and draw.

### Julia, Mandelbrot and Newton

Three fractals in the plane. In the first two every pixel jumps about by one rule, and its color says how soon it got away; *Mandelbrot* goes 14,000 times closer and back again. *Newton* solves an equation with five answers from every pixel, and each answer has its color. Drag in *Julia* and *Newton* to bend the rule, and in *Mandelbrot* to move the picture.

### Menger, Pearls and Coral

Three fractals in space. *Menger* flies through a cube that has lost its middle, over and over. In *Pearls*, space is folded and turned inside out until balls fill the gaps between balls. *Coral* is a Julia set of four dimensions, cut open. Drag to look around.

### Tree

A trunk, and at its end the same tree twice, smaller and turned. Drag to spread its branches.

### Laser, Room, Gem, Balls, Lantern and Ruins

Path tracing, without the engine's: every frame follows one or two rays through each pixel, and all frames together are the picture. It starts noisy and gets cleaner while you look; dragging starts it again.

*Laser* sends white light through prisms, and each color bends its own way. *Room* is a box with one lamp, where the walls color each other. *Gem* is a cut stone with its fire, *Balls* a field of balls behind a lens, *Lantern* throws colored light into fog, and *Ruins* is a fractal in the evening sun. Drag to look around; in *Laser*, dragging sideways turns the first prism.

### Flatland, Mirrors, Cradle and Bubbles

Ray tracing that moves. *Flatland* is light in a flat world, and the left mouse button is a lamp in it. *Mirrors* is a box that throws every ray back up to thirty times, *Cradle* is Newton's, and the colors of *Bubbles* come from how thin their skin is. Drag to look around.

### Lava, Tunnel, Fire and Glass

A lamp with wax that melts together, a way through neon light, flames, and a stained-glass window. Hold the left mouse button: it is one more blob in the lamp, blows into the fire, and moves the sun behind the window.

### Aurora, Ocean and Rain

Northern lights over a lake, the sea in the evening, and a wet window in front of a street, where every drop is a small lens. Drag to look around, and wipe the window with the left mouse button.

### City, Planet and BlackHole

A flight over a city at night, a planet with seas, clouds and lamps on its dark side, and a black hole that bends the light around it, so that the disk behind it shows above. Drag to look around.

### Life, Turing and Ripples

Three toys that remember their last picture, as *Ink* does: Conway's *Game of Life*, the two substances that give a leopard its spots, and a pond with pebbles. Hold the left mouse button to plant cells, to drop some in, and to touch the water.

## Write your own

1. Open `Assets/Shaders/Playground.slang` and change it, or copy it under a new name.
2. Write a `mainImage` below the line that includes `ShaderToy.slang`, just as on the website.
3. Select *Shader Toy* in the scene and add the name of the file to *Toys*.

A toy with a buffer has a second file: `Ink.slang` has `InkBuffer.slang`, which includes `ShaderToyBuffer.slang` and its name stands in *WithBuffer* as well. The pictures for `iChannel1` to `iChannel3` are chosen in the Inspector too.

`iDrag` isn't on the website: it says how far the mouse was dragged since the toy started. `iMouse` jumps to where you click; with `iDrag`, a view goes on from where you left it.

`ToyInputs.slang` has the names of GLSL, so most shaders work as they are. A few lines need a change, because Slang is stricter: a constant outside a function is `static const`, a variable outside a function is `static`, two vectors are compared with `all( a == b )`, and `precision` lines go away. Cube maps, sound, the keyboard as a texture, and more than one buffer are not there.

Most shaders on ShaderToy belong to whoever wrote them, and not every license lets you use them in a game. Look at the top of the shader before you take it along. The ones here were written for this demo and have Mikoto's license.

## Files

| File | What it is |
|---|---|
| `ToyInputs.slang` | `iTime`, `iMouse`, `iResolution` and the others, and the names of GLSL |
| `ShaderToy.slang`, `ShaderToyBuffer.slang` | what calls `mainImage` for the picture and for a buffer |
| `ShaderToy.cs` | the script: it gives the shader its numbers and draws it with a `RenderPass` |

Buffers need Vulkan or Direct3D 12. With Direct3D 11 and OpenGL, the toys with a buffer are left out, and the others have slightly different colors, because there the picture goes through tone mapping.
