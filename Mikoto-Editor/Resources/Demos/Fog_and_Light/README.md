# Fog and Light

A hall full of haze, so that light itself can be seen: sunbeams, spotlights and lamps in fog.

Press Play and walk with WASD. Move the sun with *Sun's height*, and stop the spotlights with **G**.

## Stations

### Sunbeams

Haze is air with something in it: 4 % of the light is scattered every two meters. Each narrow window cuts a sheet of light out of the sun, and columns cut dark shafts into it. Beams are brightest when you look towards the sun.

### Spotlights

Three cones that add up to white where they cross, in the air as well as on the floor. You block them: stand in one and look for your shadow in the haze.

### Lamps in the fog

A second, much denser fog lies on the ground and thins out upwards. The lamps have a glow around them that no effect draws: it is their light in the fog.

## Try it in the editor

- *Hall haze* and *Ground fog* are actors with a **Fog** component: a box, a ball or the whole world.
- Their **volume material** has the density. *Scattering* is the share of light each meter turns aside, *Anisotropy* how much of it goes on forward. Above 0, beams are brighter against the light.
- *Fog quality* sets how fine the grid is in which the light is worked out. Thin beams need a fine one.
