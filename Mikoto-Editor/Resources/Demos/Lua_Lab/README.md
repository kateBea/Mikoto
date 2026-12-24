# Lua Lab

Mikoto's Lua is Luau: types you can add, loops that can't freeze the game, and native code for scripts that ask for it.

Open `Scene/Lua_Lab.mktscn` and press Play. Walk with WASD ( Shift runs, Space jumps ), orbit with the right mouse button and click the consoles with the left one.

## Stations

1. **Types.** `Turret.lua` starts with `--!strict` and says what its fields are. Change `Magnitude` to `Magnitud` in it and save: Compiler Status names the file and the line. Scripts without types keep working as before.
2. **An endless loop.** Click the console: the script never leaves its loop, the game waits for two seconds, then the loop ends with an error that names its line.
3. **Interpreter and native code.** Two flocks run the same script. The right one starts with `--!native`, so it is compiled to machine code. The signs show what one step of 200 birds costs in each.
4. **Benchmark.** Click the console for the time of three loops: numbers, calls into the engine, and `Vector3`.

## Notes

- `Vector3` is a value of the language: it makes no garbage, and it can't be changed in place. Write `v = Vector3( v.X, 2, v.Z )`.
- A property with a number is a Float. A whole number says so: `Count = { Type = "Int", Default = 200 }`.
- Native code helps scripts that do a lot of maths in loops. It does nothing for calls into the engine.
- Every script has globals of its own. What scripts share goes in the table `Shared`.
- `Scripting.md` in the engine's sources has the rest, and how to set up VS Code.

## Scripts

`Assets/Scripts/Lua`: `Turret`, `Circler`, `EndlessLoop`, `FlockInterpreted`, `FlockNative` ( the same code ) and `Benchmark`. `Assets/Scripts/CSharp` has the shared player.
