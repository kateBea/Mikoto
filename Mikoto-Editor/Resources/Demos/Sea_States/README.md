# Sea States

Calm, breeze and storm in tanks side by side, a fourth tank whose weather you change, and stairs that lead below the surface.

Open `Scene/Sea_States.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button.

| Key | What it does |
| --- | --- |
| **1** to **4** | Calm, breeze, rough and storm in the weather tank, over ten seconds |
| **5** | A sea state kept as an asset: `Assets/Seas/Old swell.mktsea` |
| **Q**, **E** | Turn the wind of the weather tank |

## What to look at

- **Foam** grows where crests fold and stays behind them until it fades.
- **Long and short waves**: the long ones run in parallel, the short ones fan out. Compare the breeze with the storm.
- **Light** shines through thin crests when you look towards the sun.
- **Spray** flies off breaking crests near you; the calm sea has none.
- **The stairs** in the calm tank: no wall holds the water back, only two *Dry areas*. Look up at the surface and out into the water.
- **The boats** stay dry inside while they roll.

## Stations

### Calm

3 m/s of wind and hardly any swell: ripples that catch the light, no foam. The stairs lead below the surface: a dry area keeps the water out, without any wall.

### Breeze

9 m/s. The first white crests, and foam that trails behind them until it fades. New water starts like this.

### Storm

22 m/s over 300 km of sea, and an old swell under it. Long waves run in parallel, short ones every way. The foam lies in streaks and drops fly off the crests.

### Change the weather

Choose the weather under *Try it* or with 1 to 5: calm, breeze, rough, storm, and a sea state kept as an asset ( `Assets/Seas/Old swell.mktsea` ). Q and E turn the wind. A change takes ten seconds and the waves go on without a break ( Water.BlendTo ).

### Below the sea

You stand under water, and it's dry: a DryArea cuts the surface, the underwater look and buoyancy together. Step out of it and you're in the sea.

## Try it in the editor

- Open the **Water** panel ( Rendering ) and select a tank: change its sea state, watch the wave profile, or show height, slope, foam or cascades instead of the shading.
- With a tank selected, drag the tips of the *Wind* and *Swell* arrows in the viewport.
- In the Inspector, **Look** has clear, ocean, lake and muddy water. Save your own weather with **Save as...**; it becomes a `.mktsea` file.

## Scripts

- `WeatherStation.cs` changes the weather with `Water.BlendTo` and `Water.BlendToAsset`.
- `Buoy.cs` asks `Water.Sample` for the surface and rides on it, without physics.
- `WaveGauge.cs` measures the waves in front of each deck.
- `Moored.cs` holds the boats, which float by physics.

The meshes and sounds are made for this demo.
