# Depth of Field ( path traced )

Five shots that each test one part of depth of field, in two projects with the same scene: *Depth_of_Field* renders with raster and blurs the finished picture, *Depth_of_Field_PathTraced* traces rays through the lens. The path-traced one is the correct picture; compare the raster one with it.

Open `Scene/Depth_of_Field_PathTraced.mktscn` and press Play. The ground, sun and sky are those of *Prefab Playground*. The camera is fixed, and nothing moves until a key is used, so the path tracer can settle.

## Keys

- **1** to **5** cut to a shot.
- **F** racks focus between the shot's near and far subject, over 1.5 seconds.
- **Up** and **Down** move focus; **Left** and **Right** open and close the aperture.
- **B** changes the diaphragm: 5 or 6 straight blades, 7 curved ones, or a round opening.
- **G** turns depth of field off and on.

## Shots

1. **Focus rail**. Seven bunnies from 1.6 to 12.5 m. Blur grows quickly in front of the focus plane and levels off behind it.
2. **Bokeh**. Small, very bright lamps against a dark wall, behind and in front of the bunny. Each far lamp should be an evenly bright disk with the aperture's shape. The five near ones should show the same shape upside down ( easy to see with 5 blades ).
3. **Through a fence**. A blurred wire fence 1 m away and a sharp mosaic at 4 m. The mosaic should stay sharp right next to the wires. **F** focuses on the fence instead.
4. **Slightly out of focus**. Fine lines from 2.4 to 6.8 m at f/4. They should soften gradually and evenly on both sides of the focus plane.
5. **Hair and glass**. Thin strands and a glass ball in focus, 4.6 m in front of a mosaic. They should be sharp against the blurred wall. The two tinted panes on the right are at the same distance: raster blurs the upper one with the wall behind it, and keeps the lower one sharp because its material has *Draw after depth of field* on. The path tracer keeps both sharp. The raster project adds smoke that is drawn after depth of field too.

## Comparing in the editor

In the path-traced project, open *Reference Renders*, choose a resolution and samples, and render and save a golden. *Compare raster* then renders the same view with raster, depth of field included, and shows where the two differ.

Particles and world text are drawn over the traced picture, not through its lens, so the path-traced project leaves the smoke out. Raster also limits its blur to 4% of the image's width, so disks wider than that come out smaller than in the traced picture.

## Script

`Assets/Scripts/CSharp/FocusPuller.cs` uses the camera's `DepthOfField`, `FocusDistance`, `Aperture`, `FocalLength`, `BladeCount` and `BladeCurvature`. The poses are the actors named `Shot N / camera`, with `Shot N / near` and `Shot N / far` marking what to focus on.
