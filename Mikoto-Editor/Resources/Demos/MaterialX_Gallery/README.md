# MaterialX Gallery

MaterialX's noise library in Mikoto's material graph, a material function and material instances. Every material in Assets/Materials is a graph: double-click it to open the editor and its generated code.

## Stations

### Perlin noise

Left: 3D Perlin through a sharp color ramp, as marble veins. Right: the same node in 2D mode ( reads Position.xy, like MaterialX's texcoord noise ): it streaks along z.

Perlin lies around zero, so both pass through Remap01, a material function ( Remap01.mfunc ) called from the graph.

### Fractal noise

Six octaves of Perlin, each at twice the frequency ( lacunarity 2 ) and half the amplitude ( diminish 0.5 ), ramped to rock.

Octaves are a node setting; lacunarity and diminish are pins you can drive from other nodes.

### Cell noise

One random value per unit cell, no interpolation: a stepped color ramp turns it into a mosaic of four tiles.

Cell noise already lies in [ 0, 1 ), so it skips the remap.

### Worley noise

Left: the distance to the nearest feature point ( F1 ) drives both the base color and an emission ramp: glowing cracks. Right: solid cells, each cell's random value instead of the distance ( a node setting ).

The Distances output also carries F2 and F3.

### Parameters and instances

Noise_Master exposes Tint A, Tint B, Scale and Roughness as parameters. The four spheres are instances: each file stores only its parent and the values it overrides, like MaterialX variants ( which import as instances ).

Edit Noise_Master and every instance follows; edit an instance's values in the inspector without touching the graph.

Remap01.mfunc is the material function used by the Perlin and fractal graphs ( noise around zero to [ 0, 1 ] ).

## Controls

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets.
