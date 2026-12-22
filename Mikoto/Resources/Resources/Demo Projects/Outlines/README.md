# Outlines

The Outline component: lines around actors for pickups, targets and selected units, drawn through what stands in front or hidden by it.

Open `Scene/Outlines.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button and click things with the left one. The outlines show in the Scene view too, without Play; only the ones scripts switch need it.

## Stations

1. **Color and width.** Three outlines, 2, 6 and up to 16 pixels wide. The third one's width follows a script.
2. **Groups.** The same tower of blocks twice. On the left every block has group 4, so one line goes around the tower. On the right each block has a group of its own.
3. **Hierarchy.** The cart's outline covers the wheels and the load under it. The lantern has an Outline of its own, in orange. The flag has one that is switched off, which keeps the cart's from covering it.
4. **Behind a wall.** The patrol stays outlined where the wall hides it. Click the wall: the line gets faint behind it, then hidden, then as before.
5. **In reach.** The chests' outlines fade in and widen as you walk closer.
6. **Selected units.** Point at a unit for a white line of its own. Click units to select them: they share a group, so units that overlap on screen get one line.
7. **Behind objects.** The same ball and block behind a low wall, three times, with **Behind objects** at 1, 0.3 and 0. The wall never gets a line of its own along its edge.
8. **Added while playing.** Each click on the console adds an Outline to the next crate, the fourth removes them all.
9. **What it goes around.** Text and an animated character, besides the meshes of the other stations.

## Notes

- **Group** is any number. Where two groups touch, the higher number's line is on top.
- **Width** is in pixels of the rendered image, 1 to 64, so a line is as wide far away as up close.
- **Behind objects** is how strongly the line shows where something stands in front, from 0 ( hidden ) to 1 ( through everything, the default ). Transparent objects don't count as something in front, and neither does anything less than about 5 cm in front.
- In a group with different colors, each actor keeps its own color along its part of the line.
- An outline covers every actor below its own, except those with an Outline themselves.
- The editor's selection is separate: a selected actor shows both lines.
- The Compatibility renderer has no **Behind objects**: it outlines the part of an actor that is visible.
- The component is under Add Component > Rendering.

## Scripts

`Assets/Scripts/CSharp` has `OutlinePulse` ( 1 ), `Turning` ( 3 ), `Patrol` and `WallSwitch` ( 4 ), `ProximityOutline` ( 5 ), `Selectable` ( 6 ), `OutlineConsole` ( 8 ) and the shared player.
