# Denoisers

One path-traced room and three ways to clean its picture. One path per pixel is noise; the denoiser makes a picture of it.

Press Play and walk with WASD. Choose a *Denoiser* under *Try it*, and *Noise* under *Shown* to see what it gets. This demo needs a graphics card with ray tracing.

## Stations

### Soft shadows

The shadow under the table is dark near the legs and fades out. A denoiser knows only a handful of points there, so it must guess how wide the edge is. Look for blotches that slowly move.

### Reflections

The stripes in the mirror ball should be sharp, those in the brass ball and the floor soft. Many denoisers blur all three alike.

### Glass and wires

Behind the glass, the denoiser has to know the wires that are seen through it and not the glass in front. The wires alone test how much detail survives.

### Things that move

Balls in motion, their shadows and their reflections. What the last frames knew is wrong here, so a denoiser either trails or shows noise. Compare *Paths per pixel* 1 and 8.

## Which one to take

- **DLSS** ( Ray Reconstruction ) is the best in motion and scales the picture up at the same time. NVIDIA RTX cards only.
- **NRD** runs on every card with ray tracing and costs least. It needs the light split into parts, which the engine does.
- **OIDN** gives the cleanest still picture. It takes longer, so it is for pictures that stand still and for baking.

*Project Settings > Renderer > Denoiser* has the choice for your project. *Automatic* takes DLSS where it runs and NRD elsewhere.
