# Arena

A small shooter for up to four players, or for one against moving targets. One machine decides what happens; every player still walks and shoots without waiting for it.

Press Play to play alone. To play together in the editor, choose the number of players with the button beside Play, and click a view to play it.

WASD walks, Shift runs, Space jumps. The right mouse button looks around and aims, the left one shoots, **E** opens the door in front of you.

## Stations

### Starting places

Every player begins in another corner. The server makes the character when the player's machine has loaded the scene, and gives it to that player: from then on their keys move it.

### The house

Two doors that everybody can use. The player asks the server to open one, and the server looks whether they stand beside it. Only *open* or *closed* travels; each machine slides the door by itself.

### Crates

Loose bodies that the server simulates and everybody sees. Shoot them, or push them around. They are sent to players nearby only, and nothing is sent while they lie still.

### Targets

Moving targets for one player, or for a match between friends. A shot goes to the server with the moment the player saw. The server puts everything else back to where it was then, so what looked like a hit is one.

### Health

The green cross gives back half of the health to whoever comes first. Who that is, only the server decides, so it can't happen twice.

## Try a bad connection

The button beside Play also makes the line between the players worse. Set *Delay* to 150 ms and *Lost packets* to 5 %, and walk: your own character still answers at once, and the others move smoothly. **Tools > Network** shows what goes back and forth, and which actors cost the most.

## On two computers

Start the built game on both. On one press *Host a game*, on the other *Find a game on this network*. For a computer elsewhere, set the *Address* of the *Game* actor and press *Connect*; the host's router has to pass on UDP port 7777.

A server without a window, a graphics card or a player of its own:

```
MikotoRuntime --project Arena.mktproj --server --port 7777
MikotoRuntime --project Arena.mktproj --connect 192.168.0.7
```

## Scripts

- `ArenaGame.cs` hosts, searches and joins, and gives every player a character.
- `ArenaPlayer.cs` walks ahead of the server ( `PredictedBehaviour` ), asks it to shoot ( `[ServerCall]` ), and shows what it says ( `[ClientCall]`, `[Replicated]` ).
- `ArenaDoor.cs`, `ArenaPickup.cs` and `ArenaTarget.cs` are the smallest examples of each.

Several players in one editor share the scripts' static fields, because they run in one program. What belongs to one game stays in fields of a behaviour here.

The character is by Kay Lousberg (KayKit Adventurers, CC0) and belongs to *Character Lab*. The sounds were made for these demos.
