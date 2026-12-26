# Shader Lab

Shaders that belong to the project, not to the engine: birds that fly on the graphics card, a wall that is alive, a canvas to paint on, a night vision device, a thermal camera and a laser scanner.

Press Play and fly around. Point the middle of the view at the canvas and hold the left mouse button to paint; do the same at the wall to throw cells in. **B** frightens the birds, **H** turns the thermal camera on.

Every shader is a short text in `Assets/Shaders`. Change one while the game runs, save it, and look.

## Stations

### Birds

8,000 birds, and no actor among them. `Flock.slang` sorts them into a grid, so that each looks only at its neighbours, and moves them; `Birds.slang` draws every bird out of four triangles without a mesh. The script writes them once and then only says how much time has passed.

Fly into the flock, or press **B**.

### Living wall

Conway's *Game of Life* on 256 × 160 cells. Two textures take turns: a compute shader reads one and writes the other. Hold the left mouse button and look at the wall to throw cells in.

### Canvas

A texture that keeps what is written into it. `Brush.slang` paints from where the brush was to where it is now, with lines from its bristles; `Canvas.slang` shows the paint, and a ring where the brush would touch it.

### Dark room

A screen effect needs no script. `NightVision.slang` has a struct that implements `IScreenEffect`; the material *Night Vision* names it, and a post-process volume in this room uses the material. Its members are sliders in the Inspector, because the shader gives them ranges.

Go in, around the screen.

### Warm things

**H** turns a thermal camera on, everywhere. It is a pass of its own in the frame: one step gathers heat from the depth and the normals of the scene, two blur it at half the size, and one lays it over the picture. The script declares what each step reads and writes; the engine does the rest.

The ice on the table takes heat away.

### Scanner

A scanner that sends 40,000 rays a second through the scene, with the ray tracing of the graphics card. Where they end is drawn as a small model of the whole place, on the table. Fly in front of the scanner: a visitor has no body, but the birds don't either, so neither shows up.

It stays dark on a graphics card without ray tracing.

## Try it

1. Open `Assets/Shaders/Birds.slang` with a double click. The *Shaders* panel shows its parameters, its text and a preview.
2. Press *Edit*, change `color` and save while the game runs. The birds change at once.
3. Write something wrong. The error appears in the panel, with its line, and the birds go on as they were.

New shaders come from the Content Browser: *Create > Shader*.

## Files

| Shader | What it is |
|---|---|
| `Flock.slang`, `Life.slang`, `Brush.slang` | compute shaders that a script dispatches |
| `Birds.slang`, `LifeWall.slang`, `Canvas.slang` | vertex and pixel shaders for `Graphics.DrawProcedural` |
| `NightVision.slang` | a screen effect of a post-process material |
| `Heat.slang`, `HeatBlur.slang`, `HeatOverlay.slang` | the steps of the thermal camera's `RenderPass` |
| `Scan.slang`, `ScanModel.slang` | rays through the scene, and the points they find |
| `Bird.slang`, `Board.slang` | what two of the others share |

Shaders of a project need Vulkan or Direct3D 12. With another graphics API their stations stay empty.
