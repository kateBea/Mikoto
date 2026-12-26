# Car Demo

A drivable car and a yard that tests its suspension: bumps, a bridge that hangs in joints, jumps and a slalom.

Press Play and drive with WASD. Space brakes, Shift pulls the handbrake, and the right mouse button turns the camera.

## Stations

### Bumps

Five low bars across the road. Each wheel has its own spring and damper, so the body stays calmer than the wheels.

### Suspension bridge

Twenty planks held by joints between two ramps. They sink under the car's weight and swing after it.

### Jump ramps

Three ramps of 10, 15 and 20 degrees. In the air nothing drives the car; on landing the springs take the speed out.

### Slalom

Posts to weave through, and beside them bumps that hit one side of the car at a time.

## How it works

The car is a rigid body with a **Vehicle** component, and each wheel an actor with a **Vehicle wheel**. Select them while driving to change suspension, engine and tire grip. `CarDemo.cs` only passes on what the driver wants, with `Vehicle.SetInputs`, and moves the camera.
