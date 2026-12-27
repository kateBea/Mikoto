# Scripting intermedio

Scripts que trabajan juntos: siete estaciones de comportamientos que se usan entre sí, física, corrutinas, actores nuevos, los componentes del motor, acciones de entrada y recursos programables, cada una en C#, Lua y C++, lado a lado. Ábrelo desde el selector de mundos, pulsa Play y haz clic en la vista de juego.

Camina con WASD ( Shift corre, Espacio salta ); mantén el botón derecho del ratón para girar la vista y usa la rueda para acercar. R devuelve al jugador al principio.

## Estaciones

### Varios comportamientos, un actor

Un actor puede llevar muchos comportamientos, en cualquier lenguaje. Se encuentran entre sí igual que encuentran componentes: GetComponent<Spinner>() en C#, actor:GetBehaviour( "Spinner" ) en Lua y GetBehaviour<Spinner>( actor ) en C++. RequireComponent añade el que hace falta junto con el comportamiento.

Cada cubo tiene un Spinner y un SpinBooster. Mantén B: los SpinBooster aceleran a sus Spinner e iluminan los cubos.

### Física desde los scripts

Physics.Raycast encuentra lo que toca un rayo: cada escáner barre y su haz se detiene en los postes ( o en ti ). Pulsa V: las cajas saltan con Rigidbody.AddForce, y OnCollisionEnter avisa de cada aterrizaje. Pisa una placa: OnTriggerEnter y OnTriggerExit, porque un colisionador disparador avisa de los solapes en vez de chocar.

### Corrutinas

Una corrutina es una función que puede esperar: IEnumerator y yield en C#, coroutine.yield en Lua, co_await en C++. StartCoroutine la pone en marcha; WaitForSeconds, WaitUntil y WaitWhile la detienen entre fotogramas.

Cada luz recorre sus colores en un solo bucle, sin temporizadores en Update. Mantén P para dejar las luces en rojo ( WaitWhile ).

### Crear y eliminar actores

Actor.Instantiate copia un actor ( con sus hijos, componentes y comportamientos ); Actor.Destroy elimina uno. Cada fuente copia su bola oculta hasta llenar su reserva y luego reutiliza la bola más antigua con SetActive: con la reserva llena no se crean más actores.

Pulsa X: las reservas se destruyen y se llenan de nuevo.

### Componentes del motor

Los scripts manejan los componentes del motor: cada lámpara parpadea ( Light ), y J, K o L hace que su bailarín cambie de baile ( Animator.CrossFade ), lanza partículas ( ParticleSystem.Restart ), toca una campanilla ( AudioSource.PlayClip ) y cuenta las pulsaciones en la pantalla ( Canvas.SetText, arriba a la derecha ).

### Acciones de entrada

Las acciones de entrada nombran lo que hace el jugador, no qué tecla: Ajustes del proyecto > Input actions asigna Horizontal, Vertical y Jump a WASD, las flechas y el stick izquierdo y el botón sur de un mando. Input.GetAxis y GetActionDown las leen por su nombre.

Camina, usa las flechas o un mando: los discos siguen las acciones.

### Recursos programables

Un recurso programable son datos en un archivo propio ( el ScriptableObject de Unity ): una clase ColorScheme y los archivos Warm y Cool hechos con ella ( Assets/Data ). El SchemeLamp de cada lámpara nombra un archivo; las que nombran el mismo lo comparten.

Abre un archivo ( doble clic en el explorador de contenido ) y cambia sus colores durante Play: todas las lámparas que lo usan lo siguen.

## Dónde están los scripts

- C#: `Assets/Scripts/CSharp`; Lua: `Assets/Scripts/Lua`; C++: `Assets/Scripts/Cpp`.
- `Assets/Audio/Chime.wav` es una campana sintetizada hecha para esta demo.

El jugador es el comportamiento compartido `ThirdPersonPlayer`, en C#.
