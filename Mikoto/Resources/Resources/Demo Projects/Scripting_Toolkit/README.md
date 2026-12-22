# Scripting Toolkit

Tools scripts use while you build a game: debug drawing, tags, layers and adding components while playing.

Open `Scene/Scripting_Toolkit.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. The HUD shows what each station's script sees. Every script is in `Assets/Scripts/CSharp`; the same calls exist in Lua and C++ ( see the guide's tables in `Scripting.md` ).

## Project settings

*Project Settings › Tags and layers* holds this project's tags and layer names. Besides Unity's usual tags it has **Pickup**, **Hazard** and **Crate**, and it names layer 2 **Glass** and layer 3 **Targets**. Layer 0 ( Default ) and layer 1 ( Ignore Raycast ) are built in. Select an actor to see its tag and layer under its name in the Inspector.

## Stations

1. **Debug drawing** ( `DebugScanner.cs` on *Scanner / post* ). A fan of rays turns around the post. Each frame it casts them with `Physics.Raycast` and draws them: `Debug.DrawLine` in green to a hit, with a `Debug.DrawSphere` dot there, and `Debug.DrawRay` in red to full length for a miss. `Debug.DrawBox` outlines the scanner's head. Lines without a duration last the frame they were drawn in, so the script draws them every frame. Your trail is different: a `DrawSphere` every 0.4 s with a duration of 4 seconds, so each crumb disappears on its own. Lines show in the editor only; a built game skips them.
2. **Tags** ( `TagRadar.cs` on *Tag radar* ). The glowing orbs are tagged *Pickup* and the red blocks *Hazard*. Every frame `Actor.FindActorsWithTag( "Pickup" )` finds the orbs that are left: those within 9 m get a radar line from your chest, and walking into one collects it ( `Actor.Destroy` ). The red blocks are solid: `Physics.OverlapSphere` around you returns what you touch, and `CompareTag( "Hazard" )` picks the hazards out. The player itself is found with `Actor.FindWithTag( "Player" )`.
3. **Layers** ( `LayerLaser.cs` on *Laser* ). The laser casts down its lane through a purple ghost block on *Ignore Raycast*, a blue pane on *Glass* and a red target on *Targets*, to a wall on *Default*. Press **L** to change the ray's layer mask. The beam stops at the first body whose actor's layer is in the mask, and the HUD names it and its layer ( `LayerMask.LayerToName` ):
   - **default** ( `LayerMask.DefaultRaycastLayers`, what a query uses without a mask ): every layer but Ignore Raycast, so it passes the ghost and stops at the glass;
   - **Targets only** ( `LayerMask.GetMask( "Targets" )` ): through the glass to the target;
   - **Default only**: straight to the wall;
   - **Glass and Targets** ( `GetMask( "Glass, Targets" )` ): the glass again;
   - **Everything** ( `LayerMask.Everything` ): the ghost too.
   Stand in the beam: you are on Default, so you block every mask but Targets only and Glass and Targets.
4. **AddComponent** ( `ComponentWorkshop.cs` on *Workshop console* ). The crate on the shelf has a Box collider and no Rigidbody, so it is a static body. Near the console:
   - **E** copies it above the pad ( `Actor.Instantiate` ), tags the copy *Crate*, and gives it a Rigidbody ( `AddComponent<Rigidbody>()` ). A new Rigidbody starts kinematic, as one from the Add Component menu does, so the script sets `IsKinematic = false` and the crate falls;
   - **T** gives the newest crate a Light ( `AddComponent<Light>()`, then its colour, intensity and range ), or takes it away ( `RemoveComponent<Light>()` );
   - **R** removes the Rigidbody from every actor tagged Crate: they freeze where they are, still solid.
   The blue dot marks the drop point. After twelve crates the oldest goes.
