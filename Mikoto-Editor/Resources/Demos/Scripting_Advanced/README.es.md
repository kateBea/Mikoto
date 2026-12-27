# Scripting avanzado

Todas las funciones de scripting en C#, Lua y C++, lado a lado, y un pequeño juego que usa los tres lenguajes a la vez. Ábrelo desde el selector de mundos, pulsa Play y haz clic en la vista de juego.

Camina con WASD ( Shift corre, Espacio salta ); mantén el botón derecho del ratón para girar la vista y usa la rueda para acercar. R devuelve al jugador al principio.

## Estaciones

### Orden de ejecución

Cada actor lleva OrderThird, OrderFirst y OrderSecond, en ese orden. ExecutionOrder fija cuándo se ejecuta una clase respecto a las demás: primero la más baja, 0 por defecto ( [ExecutionOrder] en C#, ExecutionOrder = n en Lua, MKT_CLASS( ExecutionOrder = n ) en C++ ). Preferencias > Project > Orden de ejecución de scripts lo cambia por proyecto.

DisallowMultiple impide una segunda copia en el mismo actor.

### Padres, hijos y espacios

La LocalPosition de un hijo está en el espacio de su padre; Position está en el mundo. Gira al padre y el hijo se mueve con él.

Cada cabeza te mira ( LookAt, con el jugador en su campo Target ), y su luna es un hijo: su posición local nunca cambia y su posición en el mundo sigue a la cabeza. TransformPoint convierte una en la otra.

### Escala de tiempo

Time.TimeScale frena o acelera el juego: DeltaTime, Elapsed, FixedUpdate y las esperas de las corrutinas la siguen; UnscaledDeltaTime y UnscaledElapsed no ( los usan los menús y las pantallas de pausa ).

T, Y y U la ponen en la Scale del comportamiento en C#, Lua y C++, y de vuelta a 1. Mira cómo todo se ralentiza, también las gemas.

### Corrutinas y async

Pulsa G: cada uno cuenta atrás desde 3 y espera a que mantengas K. C# usa un método async ( await Awaitable.WaitForSecondsAsync ); Lua, una corrutina ( coroutine.yield( WaitForSeconds( 1 ) ), y luego WaitUntil ); C++, una corrutina de C++20 ( co_await WaitForSeconds ).

Pulsa G otra vez a mitad: la cuenta anterior se detiene ( StopCoroutine ).

### Todo tipo de campos

Selecciona un cubo: su Inspector muestra un campo de cada tipo, valores ( bool, int, float, texto, vectores, color, enum ), referencias ( un actor, un componente, un comportamiento, un archivo ) y listas, con Header, Tooltip, Range, Min, Multiline y campos ocultos.

Cámbialos durante Play: los textos y los colores los siguen.

### Recarga en caliente

Cambia un script durante Play y guárdalo. Lua se recarga al momento; C# y C++ se recompilan en segundo plano ( Ventana > Estado de compilación ) y se cambian. Los comportamientos en marcha conservan sus campos: Count sigue contando.

Pruébalo: edita Message en HotReload.cs, HotReload.lua o HotReload.hh, o el color del brillo, y guarda.

### Grafos de script

Un grafo de script es un comportamiento dibujado con nodos ( Ventana > Grafo de scripts ). Se compila a Lua y se ejecuta como un comportamiento en Lua.

Este cubo ejecuta Graphs/SpinOnKey.mkscriptgraph: mantén M y gira. Abre el archivo para ver los nodos: Update, Input.GetKey, Branch, Get Rotation, Add Vector3, Set Rotation.

### El juego de las gemas

Recoge las 12 gemas antes de que se acabe el tiempo. Las torretas te disparan: con tres impactos pierdes la ronda. Pulsa Intro para empezar.

Tres lenguajes en un juego: GemGame y PlayerHealth son C#, cada Gem es Lua y cada Turret es C++. Las reglas ( C# ) y el ajuste de las torretas ( C++ ) son recursos programables en Assets/Data.

## El juego de las gemas ( al este de las estaciones )

Pulsa Intro en la arena, recoge las 12 gemas antes de que se acabe el tiempo y esquiva los proyectiles de las torretas.

- `GemGame` y `PlayerHealth` ( C# ) llevan las rondas, el HUD y las vidas; sus reglas son recursos `GameRules` ( `Assets/Data/CSharp/Easy` y `Hard` ).
- `Gem` ( Lua ) gira, flota y se oculta en OnTriggerEnter.
- `Turret` ( C++ ) apunta y dispara copias de su proyectil; sus recursos `TurretTuning` ( `Assets/Data/Cpp/Calm` y `Fierce` ) son recursos programables nativos.

Los comportamientos solo se comunican a través de la escena ( gemas activas, contactos con disparadores ), así que cada lenguaje va por su cuenta.
