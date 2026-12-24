SKY CLOUDS — fair-weather cumulus, raster

Open Sky_Clouds.mktproj from the World selector. The camera stands on open ground
looking up towards the sun. Play or Simulate drifts the clouds with the wind.

One sky layer ( 1.2 to 3 km up, 25 km to the horizon ) uses the Cloudscape density
model: a weather map sets coverage and cloud type, a height gradient per type gives
flat bases and tall rounded tops, base-shape noise remapped by coverage makes the
clouds, and Nubis³ detail erosion breaks up their edges. It is evaluated per sample,
so there is no voxel field to bake. Lighting uses the water-droplet phase function,
sky and ground ambient from the atmosphere, and aerial perspective per march segment.
Cloud shadows on the ground come from the cloud shadow map.

Renderer > Volumetric clouds switches each improvement back to compare: phase
function, ambient light, aerial perspective and march jitter.

References:
Schneider, "Nubis Cubed", SIGGRAPH 2023 Advances
https://advances.realtimerendering.com/s2023/Nubis%20Cubed%20(Advances%202023).pdf
Schneider, "The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn", SIGGRAPH 2015
https://www.guerrilla-games.com/read/the-real-time-volumetric-cloudscapes-of-horizon-zero-dawn
Jendersie and d'Eon, "An Approximate Mie Scattering Function for Fog and Cloud Rendering", SIGGRAPH 2023
https://research.nvidia.com/labs/rtr/approximate-mie
