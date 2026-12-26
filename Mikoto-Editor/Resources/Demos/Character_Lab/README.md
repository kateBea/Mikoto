# Character Lab

A small cast that plays one animation graph: walk, aim, reload while running, dodge, climb, and knock knights over.

Open it from the World selector, press Play and click the Game view.

| Key | |
| --- | --- |
| WASD, Shift | Walk, run |
| Left mouse | Shoot; the hero aims for a moment after |
| E | Raise or lower the crossbow; aiming, the hero walks sideways |
| R | Reload, also while running |
| Q | Dodge where the keys point, or back |
| Space | Jump |
| Right mouse, wheel | Look around, zoom |

## What is where

- **`Assets/Animation/Adventurer.mktanimgraph`**: the graph of the hero, the knights and the robot. One state machine moves the body; its Move state is a blend space over sideways and forward speed. A second one moves the arms and lies over the first through the UpperBody mask. Its first state has no pose, so the body shows through until the arms have something to do. Select the hero in Play and open the graph to watch it.
- **`Assets/Animation/Onlooker.mktanimgraph`**: the smallest useful graph, two states and a trigger.
- **`Assets/Models/Rogue.glb.mktclips`**: the clips' events (`Step`, `Shot`, `Loaded`) and root motion. Double-click a clip in the Animation Graph to edit them. `LabHero.OnAnimationEvent` hears the events; the dodge moves the hero by its root motion.
- **`Assets/Models/Rogue.glb.mktrig`**: the hero's rig, made from the skeleton and with its feet solver on. The other characters use the rig every person's skeleton gets by itself.
- **The Mage and the Barbarian**: goals set in the Inspector (Animator, Goals). The Mage's `RightHand` follows the crank's handle, the Barbarian's `LookAt` follows the hero's head.
- **The robot**: another skeleton with the same graph. The Rogue's clips are carried over to it.
- **The knights**: their Ragdoll is Powered, so hits push them out of the animation and they come back to it. After three hits they go Limp, fall, and get up with the clip that starts most like they lie.

The Rogue is the only model with clips. The knights, the Mage and the Barbarian have none and play hers, because a graph brings the clips of its own model.

## Stations

### One graph

Everyone here but the onlookers plays Adventurer.mktanimgraph. Double-click it in the Content Browser: a blend space walks and runs, states jump and dodge, and a layer reloads on top. Select the hero in Play and the graph shows what runs.

### Clips that speak

Every step, the shot and the reload are heard because their clips say so: events in Clip Settings. The dodge carries the hero by its root motion. Reload with R while you run.

### A look and a hand

The Barbarian's LookAt goal is tied to your head, the Mage's RightHand to the crank: goals of their rigs, set in the Inspector. No script turns a joint.

### Feet on the ground

Walk and stop anywhere on the blocks, the stairs and the ramp. The rig puts each foot down where the ground is and lowers the hips for it.

### Another skeleton

The robot plays the same graph with the same clips, made for another body. The engine carries them over from joint to joint; its script copies your numbers only.

### Hit, fall, get up

The knights' ragdolls are powered: physics follows the animation. A bolt pushes the part it meets; the third one fells the knight, who gets up where it lies.

## Credits

- Characters and animations: [KayKit Adventurers](https://kaylousberg.itch.io/kaykit-adventurers) by Kay Lousberg, CC0. Each character's parts and gear are joined to one mesh, scaled to 1.8 m, and the dodge clips got a root motion.
- Robot: Xbot from Animation Playground, by [nitwit.friends](https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf), CC BY 4.0.
- Sounds: made for this demo.
