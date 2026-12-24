# Physics 2D

Box2D in a 2D scene: rigid bodies with the 2D colliders, a tile map that collides, triggers, contacts and joints, drawn with Kenney's New Platformer Pack.

Press Play. A and D ( or the arrows ) run, Space jumps, R drops everything again. Knock the crates over, roll the saws down the ramp, and collect the coins. To the right come the joints: cross the rope bridge, push through the door, mind the paddle ( E turns it the other way ), and take the lift.

## What it shows

- **A 2D scene**: Simulation Settings > dimension 2D, Box2D. Bodies move in X and Y and turn about Z.
- **2D colliders** ( Add Component > Physics ): Box Collider 2D ( crates, bumpers ), Circle Collider 2D ( saws, and the coins as triggers ), Capsule Collider 2D ( the runner ), Polygon Collider 2D ( the ramp ), Edge Collider 2D ( the invisible walls at the level's ends ) and Tilemap Collider 2D ( the level: its solid cells merged into as few boxes as possible ).
- **Rigid body > Freeze rotation** keeps the runner upright ( `Rigidbody.FreezeRotation` ).
- **Scripts** ( C# ): `Runner2D` sets `Rigidbody.Velocity` and finds the ground with `Physics.Raycast`; `Coin2D` collects on `OnTriggerEnter`; `Bumper2D` flashes on `OnCollisionEnter` by the impact speed.
- **Joints** ( Add Component > Physics ): the rope bridge ( Bridge Segments held by Point Joints ), the door ( Hinge Joint with limits and a position motor that closes it ), the paddle ( Hinge Joint with a velocity motor ), the lift ( Slider Joint with a velocity motor ), the weight on a spring ( Distance Joint with a frequency ) and the pendulum ( Distance Joint of one length ). A joint without a Body B holds to the world, where Anchor B is a world position.
- **Joint scripts**: `Lift2D` reverses `SliderJoint.MotorSpeed` at the ends it reads from `Position`; `Paddle2D` turns `HingeJoint.MotorSpeed` around; `Rope2D` stretches a sprite between a `DistanceJoint`'s anchors.
- **Physics menu**: Show Physics Debug draws the 2D colliders; Constraints, Constraint Limits and Contact Points show the joints and touches.
- 3D colliders in a 2D scene ( and 2D colliders in a 3D one ) stay on the actor with an Inspector warning and do not collide.

## Assets

`Assets/ThirdParty/Kenney/NewPlatformerPack` holds the pack's default sheets and its license: Kenney ( https://kenney.nl ), CC0.
