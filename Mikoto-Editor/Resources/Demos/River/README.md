# River

A mountain lake, a river with a fall and rapids, and the sea: rivers as splines, a carved bed, a baked flow and boats that stay dry inside.

Open `Scene/River.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button, and follow the path down to the sea.

| Key | What it does |
| --- | --- |
| **F** | Drop a float in front of you and see where the water takes it |
| **R** | Start again at the lake |

## What to look at

1. **The lake and the river's start**: two waters that touch. The river turns into the lake over its first metres ( *Join length* ).
2. **The fall**: where the spline drops steeply the water becomes a falling sheet, with mist at its foot.
3. **The rocks**: the current goes around them, turns back behind them and piles up in front. Logs and floats show it.
4. **The rapids**: shallow, fast water that jumps and leaves foam.
5. **The mouth**: the river spreads out and takes on the sea's waves.
6. **The boats**: look inside, also while they roll. A *Dry area* around the hull keeps the water out.

## Try it in the editor

Select **River**.

- Drag a point of its spline in the viewport; the bed follows, because the landscape's *River* edit layer uses the same spline.
- Change *Width*, *Depth* or *Speed*, then press **Carve bed into terrain** and **Bake flow**. The bake runs in the background and takes a few seconds.
- **Remove baked flow** shows the river as its settings alone make it.
- Set *Debug view* on the water to *Foam* or *Slope*.

## Scripts

- `RiverWalk.cs` shows what `Water.Sample` says next to you: height, current and foam.
- `Drift.cs` sends logs and a boat down the river again and again. The current itself comes from buoyancy.
- `Moored.cs` holds a boat near its place.

The meshes and sounds are made for this demo; the ground's images come from *Terrain Workshop*, *GrassFlow Meadow* and *Forest Island V2*.
