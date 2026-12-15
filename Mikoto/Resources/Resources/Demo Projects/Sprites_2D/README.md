# Sprites 2D

Sprites, sprite animation and a tile map, drawn from Kenney's New Platformer Pack sprite sheets.

Press Play, then walk with A and D ( or the arrows ) and jump with Space. Coins are worth one point and gems five. E puts a crate in the cell in front of the player and Q takes it away again.

## What it shows

- **Sprite Renderer** ( Inspector: Rendering ): a frame from a TexturePacker XML sheet, its pixels per unit, pivot, tint, flips and sorting order. Animations are lists of frames with a rate and a loop flag; the default one plays on its own in Play ( coins spin, enemies walk, the flag waves ).
- **Tilemap**: a grid of characters, top row first, and a legend that maps each character to a frame of the sheet. Solid entries are the ones 2D physics will collide with. The sky is a second tile map with 8 m cells.
- **Scripts** ( C# ): `TileWalker` moves the player against the tile map's solid cells with `Tilemap.WorldToCell` and `GetTile`, edits it with `SetTile`, and drives `SpriteRenderer.Play` and `FlipX`. `Patrol`, `Pickup`, `PickupCounter` and `CameraFollow2D` do the rest.
- **Orthographic camera**: the camera's projection is orthographic, 10 m tall.

## Assets

`Assets/ThirdParty/Kenney/NewPlatformerPack` holds the pack's default ( 64 px ) sheets and its license: Kenney ( https://kenney.nl ), CC0.
