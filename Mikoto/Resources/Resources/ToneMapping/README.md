# Tone-mapping LUTs

`Aces2Luts.bin` holds ACES 2.0's output transforms as two 3D LUTs, read by `renderer::LoadToneMapLuts`
and sampled by `Tonemap_Helpers.slang`:

| LUT | OpenColorIO display / view | Output |
|---|---|---|
| 0 | sRGB - Display / ACES 2.0 - SDR 100 nits (Rec.709) | sRGB-encoded display values |
| 1 | Rec.2100-PQ - Display / ACES 2.0 - HDR 1000 nits (Rec.2020) | PQ-encoded display values |

Baked with OpenColorIO 2.6 from its built-in config `studio-config-v5.0.0_aces-v2.1_ocio-v2.6`, from the
colour space `Linear Rec.709 (sRGB)` (exposed scene-linear, mid grey 0.18).

Format, little-endian: the magic `MKTL`, u32 version (1), u32 LUT count (2), u32 size N (33), f32 log2
minimum (-12) and maximum (10), then each LUT's N³ RGB float32 entries, red fastest. Entry i along an
axis is the input 2^( min + i / ( N - 1 ) × ( max - min ) ).

The ACES output transforms are the Academy's ( https://github.com/aces-aswf/aces-core ), distributed
under the ACES license; OpenColorIO is BSD-3-Clause.
