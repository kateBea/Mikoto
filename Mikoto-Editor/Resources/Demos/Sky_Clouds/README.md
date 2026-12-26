# Sky Clouds

Fair weather: one layer of cumulus from 1.2 to 3 km up, out to the horizon.

Press Play and look up. The clouds drift with the wind, and their shadows cross the ground.

## Stations

### Towards the sun

Water drops send most light straight on, so edges in front of the sun glow.

### Away from the sun

The same clouds lit from the front: white tops, gray bases.

### Above the layer

From 4 km up. The flat bases and the round tops come from one height curve for each kind of cloud.

## How it works

Nothing is baked. Each step of a view ray asks a weather map how much cloud there is and of what kind, a height curve gives the shape, and noise eats into the edges. **Renderer > Volumetric clouds** can switch each part of the lighting off to compare.

## Sources

- A. Schneider, [Nubis Cubed](https://advances.realtimerendering.com/s2023/Nubis%20Cubed%20(Advances%202023).pdf), SIGGRAPH 2023
- A. Schneider, [The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn](https://www.guerrilla-games.com/read/the-real-time-volumetric-cloudscapes-of-horizon-zero-dawn), 2015
- J. Jendersie, E. d'Eon, [An Approximate Mie Scattering Function for Fog and Cloud Rendering](https://research.nvidia.com/labs/rtr/approximate-mie), 2023
