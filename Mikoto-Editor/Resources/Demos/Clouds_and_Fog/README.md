# Clouds and Fog

Clouds, mist and haze in one path-traced view: light scatters inside them the way it does in air and water drops.

Press Play and fly. The picture clears up while the camera rests. **Renderer** under *Try it* shows how close raster comes.

## Stations

### Overview

Sun, a sky of cumulus and haze over the ground. The three dark pillars cast shadows through the air.

### Ground mist

A box of fog that is thick at the ground and thins out upwards. The pillars cut dark shafts into it.

### Grid fog

A ball of fog from a 3D grid of densities: `Assets/Volumes/SoftSphere.mktvol`.

### Storm cloud

One cloud of its own, denser than the sky behind it. Move its actor and the cloud goes with it.

## Try it in the editor

- Select a cloud or a fog and click its material: density, scattering and absorption are in there. Several volumes can share one material.
- Drop another volume material on the field to swap it.
- Wind is at zero, so that the picture can settle. Give a cloud some wind to see it drift.

## Sources

- [PBRT: media](https://pbr-book.org/4ed/Volume_Scattering/Media), [volume integrators](https://pbr-book.org/4ed/Light_Transport_II_Volume_Rendering/Volume_Scattering_Integrators), [phase functions](https://pbr-book.org/4ed/Volume_Scattering/Phase_Functions)
- Alex Tardif, [GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html)
