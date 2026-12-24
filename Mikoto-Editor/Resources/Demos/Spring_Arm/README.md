# Spring Arm

An over-the-shoulder follow camera from the Spring arm component: collision with walls, automatic shoulder swap, follow lag, zoom and aim framing.

Open `Scene/Spring_Arm.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button, zoom with the wheel, press Q to swap the shoulder and hold the left mouse button to aim. Select *Orbit camera* in the Hierarchy to change the arm's settings while playing.

## How it's set up

The camera actor has a **Spring arm** component ( Add Component › Rendering › Spring arm ) whose *Target* is the player: drag the player from the Hierarchy onto the field. In Play the arm places the camera every frame, after physics and the scripts' late updates:

1. The **pivot** follows the target at *Pivot height* above its feet, easing after it at *Follow speed*.
2. The **shoulder** shifts the pivot sideways by *Shoulder offset* ( right or left ) and up by *Height near* to *Height far*, blended by the zoom.
3. The **arm** reaches back from there by *Arm length* at the view's *Yaw* and *Pitch*, and the camera looks along it.

The arm doesn't read the mouse itself. The shared `ThirdPersonPlayer.cs` sees the Spring arm on its camera and hands the view to it: it points the arm at the character it controls, feeds it the right mouse button and the wheel ( `SpringArm.Orbit`, `SpringArm.Zoom` ) and walks relative to the arm's yaw. `SpringArmDemo.cs` on the camera adds the shoulder key and aiming.

## Stations

1. **Collision.** A corridor with a low roof over its far part. A sphere of *Probe radius* is swept from the pivot to the camera against static colliders; where it stops, the camera stops. Orbit inside: the walls and the roof shorten the arm. It pulls in at once, so the camera never shows the inside of a wall, and eases back out.
2. **Shoulder swap.** An alley between a tall wall and a railing. Walking in, the wall leaves no room for the right shoulder, so with *Auto swap shoulder* the camera crosses to the left, over the railing, in *Shoulder swap time*. At the gap in the wall it swaps back. Q swaps by hand ( `SpringArm.SwapShoulder` ).
3. **Follow lag.** Run up the stairs and jump off the ledge. *Follow speed* eases the pivot after the character, the same at any frame rate, so jumps, landings and steps don't jolt the view. 0 follows rigidly.
4. **Easing out.** A grid of thin pillars. Each pillar the arm passes pulls it in, and it lengthens again smoothly afterwards instead of popping back past every pillar.
5. **Aiming.** Hold the left mouse button. `SpringArm.Aiming` blends the view over *Aim blend time* to *Aim arm length*, *Aim shoulder offset* and *Aim field of view*, and the character turns to face where the camera looks. The red dot is `SpringArm.GetAimPoint()`: the point under the crosshair, found by a ray from the camera past the character. The beam runs to it from the character's hand, the way a shot should travel, so shots land where the crosshair points even though the gun isn't at the camera.

## Settings ( Inspector, Spring arm )

- **Target**, **Pivot height**.
- **Arm length** with **Min** and **Max arm length** ( the zoom range ), **Zoom sensitivity**.
- **Yaw** and **Pitch** ( the starting view ) with **Min** and **Max pitch**, **Rotation speed**.
- **Shoulder offset**, **Right shoulder**, **Height near** and **Height far**, **Auto swap shoulder**, **Shoulder swap time**.
- **Collision**, **Probe radius**, **Follow speed**.
- **Aim arm length**, **Aim shoulder offset**, **Aim field of view**, **Aim blend time**.
- **Field of view**: 0 keeps the Camera component's own.

## Scripts ( C# )

- `SpringArmDemo.cs`: Q swaps the shoulder; holding the left button sets `SpringArm.Aiming`, places the aim marker at `SpringArm.GetAimPoint()` and stretches the beam to it; updates the crosshair and the state line.
- `ThirdPersonPlayer.cs`: the character controller shared by the demos. With a Spring arm on its camera it steers the arm; without one it runs its own orbit camera.

The `SpringArm` class is also in Lua and C++ ( Target, ArmLength, Yaw, Pitch, ShoulderOffset, RightShoulder, Aiming, FieldOfView, RotationSpeed, ZoomSensitivity, Orbit, Zoom, SwapShoulder, GetAimPoint ).

## Notes

- Collision sweeps only static colliders, so moving bodies and characters don't push the camera around.
- The arm moves its camera in Play only; while editing, the camera stays where it was placed.
