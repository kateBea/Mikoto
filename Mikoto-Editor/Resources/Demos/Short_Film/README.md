# Short film

Two characters, three cameras and a minute of story, made in the Sequencer. When it ends, the last camera glides into the game's own, and you walk on.

Press Play and watch. When the film is over, walk with WASD. **P** plays it again, **K** skips to the end.

## Stations

### By the fire

The room of the second half of the film. The guest looks at you while the film runs, because a track pulls his head there. Now he is an ordinary character of the game again.

### The table

Here stood the second camera, close to the candle. Its focus went from the flame to the fire in less than two seconds: two keys on the camera's focus distance.

### The door

Three things happen at once when it opens: a track turns the door, a second one leads the host's hand to the handle, and an event tells the fire that there is a draft.

## Look at it in the editor

- Open `Assets/Sequences/Short_Film.mktsequence` from the content browser. Drag the time in the ruler: the scene follows, and nothing in it is changed.
- Select a track to see its settings on the right. *Curves* shows how the focus of the second camera moves.
- Turn on **auto key**, move the door or a camera with the gizmo, and the track has a new key.
- The *Film* actor has the **Sequence player**. Its list of parts is where another actor can take the role of the host.

## How it hands over to the game

The last section of the camera track eases out over three and a half seconds. In that time the view goes from the film's camera to the *Orbit camera*, which has followed the host all along. The host's track is set to **keep at the end**, so he stays where the film has left him.

## Scripts

`Film.cs` plays, skips and starts over. `FireLight.cs` hears `OnSequenceEvent`, since an event track is about its actor. `FilmHero.cs` waits until the film is over.

The characters are by Kay Lousberg (KayKit Adventurers, CC0) and belong to *Character Lab*. The sounds were made for this demo.
