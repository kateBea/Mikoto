# Terrain Workshop

A landscape made with the Landscape panel's own tools, one station for each, and ground that changes while you play.

Open `Scene/Terrain_Workshop.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button, and follow the road.

| Key | What it does |
| --- | --- |
| **T** | Throw a shell; it digs a burnt crater where it lands |
| **G** | Raise a mound in front of you |

## The stations

### Falloffs

One Sculpt brush, four falloffs: smooth, linear, spherical and tip. Falloff says how much of the brush fades out, and the shape says how.

### Brush shapes

First an image tiled over the ground ( Pattern: ripples ), then one that sets the whole brush's shape ( Alpha: boulders ), turned and scaled per stroke.

### Stamps

One click each with a height: a peak, a crater, a volcano, a mesa and terraces. [ and ] turn the stamp before you press.

### Erosion

The same hill three times: as it was stamped, after Thermal erosion let its steep sides slide down, and after Hydro erosion let rain cut gullies into it.

### Flatten and Ramp

Flatten brought this ground to 12 meters; Ramp joined it to the road, click to click.

### Visibility

Visibility opens the ground: see it, fall and trace rays through it. Take the stairs into the cellar.

### Eight layers

Strips of sand, dirt, gravel, rock, mud, snow and burnt ground between the grass. The footsteps change with them, and the layers with *Relief* have real bumps close to the camera.

### Craters

Shells fall here for a while. Terrain.Sculpt takes the ground away and Terrain.Paint burns it; you, the grass and the collision follow at once.

### Terrain workshop

Everything here was made with the Landscape panel's tools. Follow the road. T throws a shell that digs a crater, G raises a mound in front of you. The road and the dry river are edit layers: hide one in the panel and the ground closes again.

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
