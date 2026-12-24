# Terrain Workshop

A landscape made with the Landscape panel's own tools, one station for each, and ground that changes while you play.

Open `Scene/Terrain_Workshop.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button, and follow the road.

| Key | What it does |
| --- | --- |
| **F** | Throw a shell; it digs a burnt crater where it lands |
| **G** | Raise a mound in front of you |

## The stations

1. **Falloffs**: the Sculpt brush with its four falloff shapes.
2. **Brush shapes**: a Pattern brush ( ripples ) and an Alpha brush ( boulders ).
3. **Stamps**: a peak, a crater, a volcano, a mesa and terraces, one click each.
4. **Erosion**: the same hill as it was stamped, after Thermal erosion and after Hydro erosion.
5. **Flatten and Ramp**: a level place and the way up to it.
6. **Visibility**: a hole in the ground with a cellar under it.
7. **Eight layers**: strips of sand, dirt, gravel, rock, mud, snow and burnt ground between the grass. The footsteps change with them, and the layers with *Relief* have real bumps close to the camera.
8. **Craters**: shells land here by themselves for a while.

## Try it in the editor

Select **Landscape** and open the Landscape panel.

- **Edit layers** ( Manage ): *Road* and *Dry river* are path layers that follow the two spline actors, and *Stations* holds everything that was sculpted. Hide one, change its opacity, or drag a point of *Road spline* in the viewport: the ground is put together again from what is below.
- **Sculpt**: every tool from the stations. `[` and `]` turn the brush, Shift reverses it, and Undo takes back a stroke.
- **Paint**: the layers, with masks by height and slope.

Your brushes write to the selected edit layer, so *Stations* can be hidden to start from the bare ground.

## Scripts

- `GroundSteps.cs` asks `Terrain.GetLayer` what is under the feet and plays that layer's clip.
- `ShellThrower.cs` digs with `Terrain.Sculpt` and burns with `Terrain.Paint`. A negative depth raises the ground.
- `RoadCart.cs` follows the road's `Spline` with `Advance`, which steps in metres, and leans with `Terrain.GetNormal`.

What scripts change lasts until the scene loads again.

The ground images and sounds are made for this demo; the grass and rock images come from *GrassFlow Meadow* and *Forest Island V2*.
