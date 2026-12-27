# Scripting básico

Un primer vistazo a los scripts en Mikoto: cinco estaciones, cada una con la misma clase pequeña en C#, Lua y C++, lado a lado. Ábrelo desde el selector de mundos, pulsa Play y haz clic en la vista de juego.

Camina con WASD ( Shift corre, Espacio salta ); mantén el botón derecho del ratón para girar la vista y usa la rueda para acercar. R devuelve al jugador al principio.

## Estaciones

### El ciclo de vida

Un comportamiento es una clase en un actor. El motor llama a sus mensajes por el nombre, en el orden de Unity: Awake y OnEnable al crearse, Start antes de su primer fotograma, luego FixedUpdate ( pasos de física ), Update y LateUpdate en cada fotograma, y OnDisable y OnDestroy al final.

Cada registro de abajo es la misma clase en C#, Lua y C++ ( LifecycleLog ). Pulsa Z: cada una se desactiva durante dos segundos ( OnDisable, OnEnable ).

### Transform y tiempo

Transform guarda dónde está un actor: LocalPosition, LocalEulerAngles, LocalScale, sus formas en el mundo, y Rotate, Translate y LookAt.

Update se ejecuta una vez por fotograma, y los fotogramas varían: multiplica las velocidades por Time.DeltaTime ( segundos desde el último fotograma ) para que el movimiento sea por segundo. Time.Elapsed es el tiempo desde que empezó Play.

Cada cubo ejecuta Spinner: Rotate más un seno de Time.Elapsed.

### Entrada

Input lee el teclado, el ratón y los mandos mientras la vista de juego tiene el foco: GetKey mientras se mantiene, GetKeyDown y GetKeyUp en el único fotograma en que una tecla baja o sube, MousePosition, GetMouseButton.

Mantén J, K o L: el cubo de C#, Lua o C++ salta ( KeyHopper ), y el texto de encima muestra lo que ve Input.

### Debug y la consola

Debug.Log, Debug.LogWarning y Debug.LogError escriben en la consola con el color del nivel; print de Lua también. Los errores de un script salen ahí una vez, con la línea que los lanzó.

Pulsa N: el Greeter de cada esfera escribe en todos los niveles. Abre la consola ( Window > Console ) para leerlos.

### Campos en el inspector

Los campos de un comportamiento salen en el Inspector: campos públicos en C#, Properties en Lua y miembros MKT_PROPERTY en C++, con Header, Tooltip y Range. Sus valores guardados vuelven en Play.

Selecciona un cubo durante Play y cambia su Tint, Speed, Amplitude o Label: el comportamiento en marcha toma el valor nuevo al momento.

## Dónde están los scripts

- C#: `Assets/Scripts/CSharp` ( un proyecto, `Mikoto.Scripts.csproj`, que el editor compila en segundo plano )
- Lua: `Assets/Scripts/Lua` ( una clase por archivo )
- C++: `Assets/Scripts/Cpp` ( un módulo que el editor compila con CMake; las macros MKT_ marcan lo que ve el Inspector )

El jugador es el comportamiento compartido `ThirdPersonPlayer`, en C#. Scripting Medium y Scripting Advanced van más allá.
