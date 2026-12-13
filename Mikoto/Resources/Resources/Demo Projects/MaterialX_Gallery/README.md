# MaterialX Gallery

Phase 34: MaterialX's noise library in Mikoto's material graph, a material function and material instances. Every material in Assets/Materials is a graph: double-click it to open the editor and its generated code.

Stations, left to right ( a black wall explains each one ):

0. Intro: import and export of .mtlx documents.
1. Perlin noise: 3D marble, and the same node in 2D mode.
2. Fractal noise: six octaves ramped to rock.
3. Cell noise: a stepped ramp makes a mosaic.
4. Worley noise: F1 distances with emissive cracks, and solid cells.
5. Parameters and instances: Noise_Master and four instances that override its tints, scale and roughness.

Remap01.mfunc is the material function used by the Perlin and fractal graphs ( noise around zero to [ 0, 1 ] ).

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets.
