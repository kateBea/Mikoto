# River

A mountain lake, a river with a fall and rapids, and the sea: rivers as splines, a carved bed, a baked flow and boats that stay dry inside.

Open `Scene/River.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button, and follow the path down to the sea.

| Key | What it does |
| --- | --- |
| **G** | Drop a float in front of you and see where the water takes it |
| **R** | Start again at the lake |

## What to look at

### The lake

One surface for each kind of water: a calm lake here, a river below it and the sea at the end. The river turns into the lake over its first meters. G drops a float: see where the water takes it.

### The fall

Where the river drops steeply it comes apart into a falling sheet. "Add mist at falls" put the spray at its foot.

### The rocks

The current goes around them, turns back behind them and piles up in front. Logs and floats show it.

### Rapids

Shallow and fast: the water jumps, slows down and leaves foam. Nothing is simulated while you play; the flow is a small file.

### The boats

Look inside, also while they roll. A *Dry area* around the hull keeps the water out.

### A river is a spline

Its points say where the middle of the water is and how wide. The same water passes everywhere, so it runs faster where it is narrow or steep.

### The bed

"Carve bed into terrain" cut this channel as an edit layer. Move a point of the spline and the bed follows. Careful: the river falls 14 meters here.

### Baked flow

"Bake flow" let water run down the river until it settled: it goes around the rocks, turns back behind them and leans out of the bends. The logs follow it.

### The sea

The river spreads out and takes on the waves of the sea. The boat is dry inside: a dry area keeps the water out of its hull.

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
