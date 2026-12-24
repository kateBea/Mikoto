Vendored from https://github.com/carbonengine/CORTAO (CORTAO Carbon Engine Implementation v1.0.0, MIT, see LICENSE.md).

- `CORTAOBase.h`, `CORTAOPrepass.h`, `CORTAOMainPass.h`, `CORTAOFilterPass.h`: upstream shader headers, unmodified except one line in `CORTAOMainPass.h` (the `projectionMatrix` constructor takes `projectionParams.z, projectionParams.w` instead of `.zw`, since Slang does not accept a vector among scalar matrix arguments).
- `tables/24x24x16x16_R16_UINT.bin`: the upstream 16-ray occluder lookup table (raw 24x24x16 R16_UINT texels).
- `tables/BentNormal16Rays_R8G8_SNORM.bin`: `g_bentNormalLookupTable16Rays` from the upstream
  `tables/normal/CORTAOBentNormalLookupTable16Rays.h`, written as raw signed bytes (65536 R8G8_SNORM entries).

Mikoto's callbacks live in `CORTAO*_Comp.slang` beside the other shaders.
