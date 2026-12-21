# OpenPBR Tour

Every parameter of OpenPBR Surface, Mikoto's one material model, one row each. A row sweeps its parameter from left to right; everything else stays at the specification's defaults, so each row shows what that one control does.

The rows run top to bottom in four panels, left to right:

1. **Base and specular:** base_metalness (copper), specular_roughness, base_diffuse_roughness (EON), specular_ior over a black base, specular_weight, specular_color on a metal (OpenPBR's F82 edge tint).
2. **Anisotropy and coat:** specular_roughness_anisotropy, coat_weight, coat_roughness over metal, coat_color, coat_darkening, coat_ior.
3. **Fuzz, transmission and the rest:** fuzz_weight, fuzz_roughness, transmission_weight, transmission_depth, subsurface_weight, thin_film_thickness.
4. **Emission and dispersion:** emission_luminance in nits (10,000 nits read as 1), and dispersion_scale, which shows only with spectral path tracing on.

Use it to compare the renderers: raster approximates the path tracer's BSDF with the same energy tables, so the rows should read the same in both. Rendering > Reference Renders can keep a golden image and measure the difference with FLIP.

Every material is a plain OpenPBR material: open one in the Material Editor to see the parameter it sweeps.

References: [OpenPBR Surface specification](https://academysoftwarefoundation.github.io/OpenPBR/), [Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf).
