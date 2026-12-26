# Depth of Field

Five shots that each test one part of depth of field, drawn two ways: raster blurs the finished picture, path tracing sends its rays through a lens. The second one is the correct picture; *Renderer* under *Try it* switches between them.

Press Play. The keys 1 to 5 cut to a shot, **F** moves focus from the near subject to the far one and back, and **G** turns the blur off and on. Nothing moves by itself, so the path tracer can settle.

## Stations

### Focus rail

Seven bunnies from 1.6 to 12.5 m. Blur grows quickly in front of the focus plane and levels off behind it.

### Bokeh

Small, very bright lamps against a dark wall, behind and in front of the bunny. Each far lamp should be an evenly bright disk with the aperture's shape. The five near ones should show the same shape upside down ( easy to see with 5 blades ).

### Through a fence

A blurred wire fence 1 m away and a sharp mosaic at 4 m. The mosaic should stay sharp right next to the wires. **F** focuses on the fence instead.

### Slightly out of focus

Fine lines from 2.4 to 6.8 m at f/4. They should soften gradually and evenly on both sides of the focus plane.

### Hair and glass

Thin strands and a glass ball in focus, 4.6 m in front of a mosaic. They should be sharp against the blurred wall. The two tinted panes on the right are at the same distance: raster blurs the upper one with the wall behind it, and keeps the lower one sharp because its material has *Draw after depth of field* on. The path tracer keeps both sharp. The smoke is drawn after depth of field, too; the path tracer leaves it out.

## Comparing in the editor

Open *Rendering > Reference Renders*, choose a resolution and samples, render and save a golden. *Compare raster* then draws the same view with raster, depth of field included, and shows where the two differ.

Raster limits its blur to 4% of the picture's width, so disks wider than that come out smaller than in the traced picture.

## Script

`Assets/Scripts/CSharp/FocusPuller.cs` uses the camera's `DepthOfField`, `FocusDistance`, `Aperture`, `FocalLength`, `BladeCount` and `BladeCurvature`. The poses are the actors named `Shot N / camera`, with `Shot N / near` and `Shot N / far` marking what to focus on.
