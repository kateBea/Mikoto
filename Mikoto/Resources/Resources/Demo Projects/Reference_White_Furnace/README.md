# Reference White Furnace

The standard energy test. Twelve white spheres (every colour 1) float inside a closed box whose walls emit radiance 1 and reflect nothing. Physics says each sphere returns exactly the light it receives, so in a correct renderer it disappears into the uniform background.

- Darker than the background: the material loses energy (single-scattering microfacets lose the light that bounces between facets; rough surfaces show it most).
- Brighter: the material creates energy.

One sphere per OpenPBR lobe combination. Top row, from left: diffuse, rough (EON) diffuse, glossy dielectric, rough metal, smooth metal, coated diffuse. Bottom row: coated metal, fuzz, glass, rough glass, thin-walled glass, thin film. Path tracing with 64 bounces; look at the accumulated image with exposure so the walls read as mid grey.

OpenPBR's energy compensation keeps every sphere within a few percent of the background; the coated and thin-film spheres may show faintly at grazing angles, as in the reference implementation.

The project ships its golden: References/Reference_White_Furnace.exr (1280 x 720) is the analytic answer, radiance 1 in every pixel. In Rendering > Reference Renders at 1280 x 720, Start render measures the path tracer against it and Compare raster measures raster; FLIP's error map shows which sphere gains or loses energy.

References: [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/), [Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf).
