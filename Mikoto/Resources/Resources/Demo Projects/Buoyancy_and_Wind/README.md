# Buoyancy and Wind

Bodies float on the simulated water surface, and the FFT ocean takes its spectrum from the world's wind.

Pools, left to right ( a black wall behind each one explains it ):

0. Intro.
1. Gerstner waves: crates and balls ride three Gerstner waves, pitching with the sampled normal.
2. Sines and a current: logs and buoys on sum-of-sines water drift with the volume's flow.
3. FFT ocean, world wind: an FFT sea whose speed and direction come from the Prevailing wind entity; change it and the sea follows. Bodies on FFT water still float on the plane ( still open: CPU access to the FFT displacement ).

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. The water material comes from Water_Laboratory.
