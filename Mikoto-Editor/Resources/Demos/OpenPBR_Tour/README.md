# OpenPBR Tour

Every parameter of OpenPBR Surface, Mikoto's one material model, one row each. A row sweeps its parameter from left to right; everything else stays at the specification's defaults, so each row shows what that one control does.

Press Play and fly along the four panels.

## Stations

### Base and specular

Base_metalness (copper), specular_roughness, base_diffuse_roughness (EON), specular_ior over a black base, specular_weight, specular_color on a metal (OpenPBR's F82 edge tint).

### Anisotropy and coat

Specular_roughness_anisotropy, coat_weight, coat_roughness over metal, coat_color, coat_darkening, coat_ior.

### Fuzz, transmission and the rest

Fuzz_weight, fuzz_roughness, transmission_weight, transmission_depth, subsurface_weight, thin_film_thickness.

### Emission and dispersion

Emission_luminance in nits (10,000 nits read as 1), and dispersion_scale, which shows only with spectral path tracing on.

## What to use it for

Use it to compare the renderers: raster approximates the path tracer's BSDF with the same energy tables, so the rows should read the same in both. Rendering > Reference Renders can keep a golden image and measure the difference with FLIP.

Every material is a plain OpenPBR material: open one in the Material Editor to see the parameter it sweeps.

## Sources

[OpenPBR Surface specification](https://academysoftwarefoundation.github.io/OpenPBR/), [Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf).
