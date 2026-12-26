# Optical Materials

Glass, water, diamond, skin, milk, metal and fog on one table, each with values that were measured.

Press Play and fly. The table is about a meter wide, and the picture clears up while the camera rests.

## Stations

### Refraction

Air, water, ice, quartz, glass, sapphire and diamond, sorted by how much they bend light, before a checkered wall. Each one also splits colors a little. **Spectral path tracing** in the renderer's settings shows it.

### Skin, marble and milk

Light enters, scatters and leaves somewhere else. The slabs in front are 2 mm thick and lit from behind, so you see what passes through.

### Rough, absorbing and thin glass

A rough surface blurs what is behind. The middle ball takes out color on the way. The sheet on the right is so thin that it doesn't bend anything.

### Metals

Gold, copper, silver and aluminum from their measured optical constants. Raster shows them with a simpler formula. The blue cube at the end isn't lit at all.

### Fog with a light inside

A box of fog with a small lamp in it. Its glass has the same density as air, so you see only the fog.

### Contact shadows

A block in a corner. The *Ambient occlusion* picture of the view shows how the corner gets darker towards its edge.

## Try it in the editor

- Select a ball and open its material: every one is an OpenPBR Surface.
- The lamp, the sun and the point light have a size. Make them smaller for harder shadows.
- *OpenPBR Tour* shows every parameter on its own.

## Sources

PBRT: [glass](https://pbr-book.org/4ed/Reflection_Models/Dielectric_BSDF), [skin and milk](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h), [how the light spreads](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.cpp) and [the measured values](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp). Font: Open Sans, SIL Open Font License.
