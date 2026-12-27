# Eventos de scripts

Los mensajes que reciben los scripts sobre lo que pasa a su alrededor, con una estación para cada grupo.

Abre `Scene/Scripting_Events.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ), gira la vista con el botón derecho del ratón y haz clic en las cosas con el izquierdo. La lista de arriba a la izquierda muestra los mensajes según llegan.

## Estaciones

### Puntero

`OnMouseEnter`, `OnMouseExit`, `OnMouseDown`, `OnMouseDrag`, `OnMouseUp`. Señala los bloques, pulsa uno y arrastra para girarlo.

### A la vista

`OnBecameVisible`, `OnBecameInvisible`. Aparta la mirada de la estatua y vuelve a mirarla.

### Empujar

OnControllerColliderHit llega por todo lo que toca tu personaje. Camina contra las cajas.

### Articulación que se rompe

`OnJointBreak`. Cada clic en el peso añade 15 kg hasta que la cuerda se rompe; unos segundos después, una nueva lo sostiene.

### Fin de la reproducción

`OnAudioFinished`, `OnParticleSystemStopped`. Haz clic en una campana: cada una inicia la siguiente. La ráfaga vuelve a empezar en otro sitio cuando desaparece su última partícula. ( `OnVideoFinished` funciona igual para un vídeo. )

### Jerarquía

`OnTransformParentChanged`, `OnTransformChildrenChanged`. Haz clic en un orbe para engancharlo a la cesta giratoria, y otra vez para soltarlo.

### Otros lenguajes

C# lee y cambia los campos de un comportamiento en Lua, y le da al cubo uno en C# y otro en Lua mientras el juego corre. Haz clic en la consola.

### Capas que chocan

Haz clic en la consola: la capa de las bolas y la de la compuerta dejan de chocar, así que las bolas caen a través.

Los mensajes de la propia aplicación también salen en la lista: haz clic en otra ventana para `OnApplicationFocus` y minimiza el juego compilado para `OnApplicationPause`. `OnApplicationQuit` escribe en la consola cuando termina Play.

## Notas

- Un comportamiento recibe un mensaje si tiene un método con su nombre; lo que ninguno escucha no cuesta nada.
- Los mensajes del ratón van al actor cuyo colisionador está primero bajo el puntero. Los disparadores y la capa Ignore Raycast no cuentan.
- Qué capas chocan es una tabla en Preferencias > Assets > Etiquetas y capas. `Physics.IgnoreLayerCollision` la cambia solo para el juego en marcha.
- `BreakForce` está en todas las articulaciones del Inspector; 0 no se rompe nunca.

## Scripts

`Assets/Scripts/CSharp` tiene una clase por estación ( `PointerBlock`, `ShyStatue`, `PushCrates`, `OverloadedRope`, `BellRelay`, `PuffLoop`, `Basket`, `BasketOrb`, `LanguageBridge`, `LayerGate` ), la lista ( `EventLog` ) y el jugador compartido. `Assets/Scripts/Lua` tiene `Counter` y `Bobbing` para la estación 7.
