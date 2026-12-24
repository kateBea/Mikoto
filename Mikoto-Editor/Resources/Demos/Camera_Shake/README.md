# Camera Shake

Camera shakes and roll: shakes placed in the world, shake patterns, shakes started from scripts and rolling the view.

Open `Scene/Camera_Shake.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. Shakes move the view only, after everything else has placed the camera, so the camera actor, its spring arm and what the game reads from it stay put. Every script is in `Assets/Scripts/CSharp`.

## Stations

1. **Distance** ( `ImpactRange.cs` on *Range control* ). Shells land down the range one after another. Each impact point has a **Camera shake source** that the script plays ( `CameraShakeSource.Play()` ). A source shakes the camera fully within its *Inner radius* ( 6 m here ), not at all past its *Outer radius* ( 32 m ), and in between by `( 1 - x ) ^ Falloff`. Stand at the front and the near impacts jolt the view while the far ones barely move it; walk down the range and it turns around. The HUD shows how far the last impact was from the camera.
2. **Patterns** ( `ShakePad.cs` on each pad ). Stand on a pad to play its source's shake; step off and it fades out over its *Blend out* ( `CameraShakeSource.Stop()` ). Each shows one way to build a shake from layers:
   - **Handheld**: one *Perlin noise* layer, slow and small, the drift of a camera held by hand;
   - **Ship deck**: a *Wave* layer of slow sines, mostly in roll and height;
   - **Recoil**: a *Keyframes* layer, a kick up and back that settles, looping four times a second, with a short narrowing of the field of view;
   - **Earthquake**: two layers added together, fast noise over a slow rolling wave.
   Select a pad and edit its layers in the Inspector while playing: changes take effect the next time you step on.
3. **From scripts** ( `ShakeDemo.cs` on the camera, `LandingShake.cs` on the player ). Press **1**, **2** or **3** anywhere for a light, firm or heavy jolt: `CameraShake.Play( intensity, duration )` plays the default shake with no source, so it reaches the camera wherever it is. **0** stops every shake ( `CameraShake.StopAll()` ). Climb the tower and jump off: landing from more than 1.3 m shakes the view, harder the farther you fell.
4. **Roll** ( `ShakeDemo.cs` ). Hold **Z** or **C** to roll the view left or right through the spring arm's *Roll* ( `SpringArm.Roll` ), **X** levels it. Then walk into the crooked room: it leans 18°, and while you look down it the script rolls the view by the same amount, so the room looks straight and the rest of the world tilts. Shakes add their own roll on top.

## Making a shake

Add **Camera shake source** to an actor ( Add Component › Rendering ). Its *Shake* has a duration ( 0 runs until stopped ), a blend in and out, and layers. Noise and wave layers take an amplitude and frequency per axis: location in meters along the view's right, up and back, rotation in degrees of pitch, yaw and roll, and the field of view in degrees. Keyframe layers take keys of the same three and loop. *Play on start* starts the shake with Play. While playing, the Inspector's **Play** and **Stop** try it in the Game view.

The editor camera rolls too: while holding the right mouse button, **Z** and **C** roll it and **X** levels it.
