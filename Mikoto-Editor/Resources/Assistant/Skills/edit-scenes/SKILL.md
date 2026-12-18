---
name: edit-scenes
description: Build or change a scene in the Mikoto editor: create actors, place them, add components, check the result.
---

# Editing a scene

1. Learn the scene: `context_snapshot`. Read `mikoto://project/agent-memory` for the project's conventions.
2. Find what you will change: `find_actors` by name, component or ancestor; `get_actor` for its fields.
3. Create what is missing with `create_actor` ( primitives, lights, cameras, model files ), under a parent to keep the tree tidy. Empty actors group others.
4. Place actors with one `set_transforms` call for all of them.
5. Add components with `add_component`, giving fields at once; change fields with one `set_component_fields` call for all actors.
6. Materials are files: `set_asset_fields` on the .mktmtl changes them, and the scene's copies follow.
7. Check: `focus` the actors and `screenshot`; `read_console` for errors.
8. Tell the user what changed; each tool call was one undo step. Save only when asked.
