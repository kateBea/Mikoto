# World Partition

Actors that walk from one streaming cell to another: they keep going, and come back where you left them.

Open `Scene/World_Partition.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. The floor is split into 16 m cells; only the ones around you are loaded.

## How it's set up

- **World Partition panel** ( Window menu ): partitioning is on with 16 m cells, a 14 m load radius and a 22 m unload radius. Those are tiny on purpose, so cells come and go in view; a real world uses hundreds of metres.
- **Tiles.** Each cell has a coloured tile with a pillar and its coordinates. They hold only a mesh and a collider, so they stream on their own ( policy *Automatic* ).
- **Scouts.** Three characters walk long lines through the cells. They have a script, which would keep them loaded, so their *Streaming* component says *Stream with its cell*.
- **Balls.** Two rigid bodies, also marked *Stream with its cell*. Push one into the next cells.
- **Floor, sun, sky, player and HUD** are always loaded.

## What to look for

1. Follow a scout: it crosses the cells beside you without a pop, although the cell it started in unloads behind it.
2. Let a scout walk out of range: the HUD says it is away. Go after it: it stands where it was when its cell unloaded, walks on in the same direction and keeps its count of metres.
3. Push a ball a few cells away, leave, and return: it is where you left it.
4. Come back to a scout's first cell: there is no second one.
5. With the World Partition panel open in Play, blue dots are the actors that are not in their first cell.

A scout stops while its cell is unloaded; it doesn't walk on unseen.

## Scripts ( C# )

- `CellPatrol.cs`: walks between two points. Its public fields ( direction, metres walked ) are stored with the actor.
- `PartitionHud.cs`: looks every tracked actor up by name each frame.
- `ThirdPersonPlayer.cs`: the character controller shared by the demos.
