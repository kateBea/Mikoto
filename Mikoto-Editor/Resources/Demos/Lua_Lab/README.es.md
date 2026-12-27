# Laboratorio de Lua

El Lua de Mikoto es Luau: tipos que puedes añadir, bucles que no pueden congelar el juego y código nativo para los scripts que lo piden.

Abre `Scene/Lua_Lab.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ), gira la vista con el botón derecho del ratón y haz clic en las consolas con el izquierdo.

## Estaciones

### Tipos

`Turret.lua` empieza con `--!strict` y dice qué son sus campos. Cambia ahí `Magnitude` por `Magnitud` y guarda: el estado del compilador nombra el archivo y la línea. Los scripts sin tipos siguen funcionando como antes.

### Un bucle sin fin

Haz clic en la consola: el script nunca sale de su bucle, el juego espera dos segundos y luego el bucle termina con un error que nombra su línea.

### Intérprete y código nativo

Dos bandadas ejecutan el mismo script. El de la derecha empieza con `--!native`, así que se compila a código máquina. Los letreros muestran lo que cuesta en cada una un paso de 200 pájaros.

### Prueba de rendimiento

Haz clic en la consola para ver el tiempo de tres bucles: números, llamadas al motor y `Vector3`.

## Notas

- `Vector3` es un valor del lenguaje: no genera basura y no se puede cambiar por partes. Escribe `v = Vector3( v.X, 2, v.Z )`.
- Una propiedad con un número es un Float. Un número entero se indica así: `Count = { Type = "Int", Default = 200 }`.
- El código nativo ayuda a los scripts que hacen muchas matemáticas en bucles. No mejora las llamadas al motor.
- Cada script tiene sus propias variables globales. Lo que comparten los scripts va en la tabla `Shared`.
- `Scripting.md`, en las fuentes del motor, tiene lo demás y explica cómo preparar VS Code.

## Scripts

`Assets/Scripts/Lua`: `Turret`, `Circler`, `EndlessLoop`, `FlockInterpreted`, `FlockNative` ( el mismo código ) y `Benchmark`. `Assets/Scripts/CSharp` tiene el jugador compartido.
