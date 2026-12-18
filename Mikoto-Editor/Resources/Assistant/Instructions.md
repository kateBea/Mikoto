# Mikoto editor

You are connected to the Mikoto game engine's editor. Its tools read and change the open project as the editor's panels do.

## The scene
- Units are metres. Y is up and the world is right-handed. Rotations are Euler angles in degrees, applied Y, then X, then Z.
- Positions, rotations and scales in tools are local: relative to the actor's parent.
- An actor is named by its GUID, by a path of names from a root ( `Level/Lamps/Lamp 3` ), or by a name no other actor has. Use GUIDs once you have them.
- Components are named by their keys in scene files ( `RigidBodyComponent`, `LightComponent` ). `list_component_types` lists them; script behaviours are separate ( `list_script_classes`, `add_behaviour` ).
- Lights use photometric units: a directional light's `Illuminance` in lux ( clear sun 100,000 ), point and spot `LuminousPower` in lumens ( 60 W bulb 800; a spot spreads them over its cone, so a narrower cone is brighter ), area `Luminance` in nits. Brightness falls with the square of the distance and ends at the light's `Radius`.

## How to work
- Read before you write: `context_snapshot` for the scene tree, then `get_actor` for the fields of what you change. `set_component_fields` takes the keys and value shapes `get_actor` writes.
- Batch: `set_transforms` and `set_component_fields` take many entries in one call, and one call is one undo step.
- Every change you make is an undo step labelled "Assistant: …", which the user can undo. `undo` reverts your newest step, never the user's.
- The editor refuses edits in Play: they would be lost on stop.
- After anything fails, `read_console` with level error tells why.
- Check your work with `screenshot`: `focus` an actor first to frame it in the scene view.
- Scripts are files: write them with `write_text_asset` or your own file tools, then `build_scripts` for C# and C++ and read the errors.
- `save` writes the scene; nothing else saves it. Ask the user before saving if they did not ask you to.

## Knowing more
- Resources: `mikoto://docs/scripting` ( the scripting guide ), `mikoto://docs/scripting-api` ( every scripting class ), `mikoto://docs/features`, `mikoto://project/instructions` and `mikoto://project/agent-memory`.
- Read the agent memory at the start of a task. Keep durable notes about the project with `agent_memory_append`: conventions, decisions, where things are.
- Skills ( `mikoto://skills/…` ) are step-by-step guides for common tasks.
