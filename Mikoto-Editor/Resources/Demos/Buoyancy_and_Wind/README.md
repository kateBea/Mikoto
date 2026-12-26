# Buoyancy and Wind

Bodies float on the simulated water surface, and the FFT ocean takes its spectrum from the world's wind.

## Stations

### Gerstner waves

Three Gerstner waves. Gerstner points move in circles, so the surface point above a body is found by a few fixed-point steps back from the rest position, exactly as the shader displaces it.

Crates and balls pitch with the slope ( the sampled normal ). Select the water: Inspector > Water simulation.

### Sines and a current

Sum-of-sines water: each wave only lifts the surface, so the height is read directly. The volume also has a flow velocity ( Water volume > Flow ): logs and buoys drift towards +x and pile up against the far rim.

Drag and angular drag come from the buoyancy component; Jolt computes the submerged volume.

### FFT ocean, world wind

An FFT ocean ( JONSWAP spectrum ) with Use world wind on: the speed and direction come from the prevailing wind at the water ( the Prevailing wind entity ), quantized so a steady wind keeps one spectrum. Change the wind's velocity and the sea follows.

Bodies float on these waves, too: their heights are read back from the graphics card.

## Controls

Press Play and focus Game. WASD walks relative to the camera, Shift runs, Space jumps, RMB orbits, the wheel zooms, R resets. The water material comes from Water_Laboratory.
