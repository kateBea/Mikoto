# Security Room

A wall of live camera screens, and a game that records itself to a video file and plays it back.

Open `Scene/Security_Room.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ) and orbit with the right mouse button. The door on the right leads to the yard, where you walk past the cameras yourself.

| Key | What it does |
| --- | --- |
| **1** to **4** | Put that camera on the main monitor |
| **L** | Change how the main monitor looks: none, LCD, LED wall, CRT |
| **V** | Start or stop recording what you see |
| **P** | Play the last recording on the playback screen |

## The camera screens

Each screen on the wall is a quad with a **Camera capture** component ( *Texture render* in the Inspector ): it shows what another actor's Camera sees. The four small screens draw 10 pictures a second at 720p, as real security recorders do; the main monitor draws 30. Every picture is a whole view of the scene, so the frame rate is what they cost.

How a picture shows is a **video material**, the same asset a Video player uses: `CRT_Monitor.mktmtl` gives the small screens scanlines and a curved glass, `Main_Monitor.mktmtl` is a flat LCD, and its *Mode* could also make the picture a printed poster lit by the room. `SecurityDesk.cs` changes the main monitor while you play with `CameraCapture.Camera` and `CameraCapture.Look`; those changes belong to that one screen and are not saved.

## Recording

`Recorder.Start( file, frameRate, quality )` records what the player sees and hears to an MP4 file ( H.264 and AAC ), encoded by the GPU while the game goes on. `Recorder.Stop()` completes it. The files are in the project's `Recordings` folder and play in any video player. **P** gives the last one to the playback screen, an ordinary `VideoPlayer`.

The red lamp in the yard flashes and beeps every two seconds, at the same moment ( `Beacon.cs` ). Play a recording and watch for both: they stay together however long it is.

Recording needs a GPU with an H.264 encoder. `Recorder.IsSupported` says whether there is one; without it *Try it* says so and the camera screens work as before. The Game view's own record button makes the same kind of file without a script.

## Stations

### Camera 4

It looks at the wall of screens, its own included. A screen that sees itself shows its last picture, so the room repeats inside it. Walk out of the door and past the cameras to see yourself.

## Scripts

`SecurityDesk.cs` has the keys, `SweepCamera.cs` turns two of the cameras, `BackAndForth.cs` moves the guards and the crane's crate, `Beacon.cs` is the lamp. They are in `Assets/Scripts/CSharp`.
