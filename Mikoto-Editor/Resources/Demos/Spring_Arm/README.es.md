# Brazo de cámara

Una cámara de seguimiento sobre el hombro con el componente Brazo de cámara: colisión con paredes, cambio automático de hombro, retraso al seguir, zoom y encuadre al apuntar.

Abre `Scene/Spring_Arm.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ), gira la vista con el botón derecho del ratón, acerca con la rueda, pulsa Q para cambiar de hombro y mantén el botón izquierdo para apuntar. Selecciona *Orbit camera* en la jerarquía para cambiar los ajustes del brazo mientras juegas.

## Cómo está montado

El actor de la cámara tiene un componente **Brazo de cámara** ( Add Component › Rendering › Brazo de cámara ) cuyo *Objetivo* es el jugador: arrastra al jugador desde la jerarquía hasta el campo. En Play el brazo coloca la cámara en cada fotograma, después de la física y de las últimas actualizaciones de los scripts:

1. El **pivote** sigue al objetivo a *Altura del pivote* sobre sus pies, suavizado con *Velocidad de seguimiento*.
2. El **hombro** desplaza el pivote hacia un lado según *Shoulder offset* ( derecha o izquierda ) y hacia arriba de *Height near* a *Height far*, mezclados según el zoom.
3. El **brazo** se extiende hacia atrás según *Arm length*, con la *Guiñada* y el *Cabeceo* de la vista, y la cámara mira a lo largo de él.

El brazo no lee el ratón. El `ThirdPersonPlayer.cs` compartido ve el brazo en su cámara y le entrega la vista: lo apunta al personaje que controla, le pasa el botón derecho y la rueda ( `SpringArm.Orbit`, `SpringArm.Zoom` ) y camina según la guiñada del brazo. `SpringArmDemo.cs`, en la cámara, añade la tecla del hombro y el apuntado.

## Estaciones

### Colisión

Un pasillo con un techo bajo al fondo. Una esfera de *Radio de la sonda* se barre del pivote a la cámara contra los colisionadores estáticos; donde se detiene, se detiene la cámara. Gira dentro: las paredes y el techo acortan el brazo. Se encoge al momento, así que la cámara nunca muestra el interior de una pared, y se estira de nuevo con suavidad.

### Cambio de hombro

Un callejón entre un muro alto y una barandilla. Al entrar, el muro no deja sitio para el hombro derecho, así que con *Cambiar de hombro automáticamente* la cámara cruza a la izquierda, por encima de la barandilla, en *Tiempo de cambio de hombro*. En el hueco del muro vuelve. Q cambia a mano ( `SpringArm.SwapShoulder` ).

### Retraso al seguir

Sube corriendo las escaleras y salta del borde. *Velocidad de seguimiento* suaviza el pivote tras el personaje, igual a cualquier tasa de fotogramas, así que los saltos, aterrizajes y escalones no sacuden la vista. 0 sigue rígidamente.

### Volver con suavidad

Una cuadrícula de pilares finos. Cada pilar por el que pasa el brazo lo encoge, y después se alarga con suavidad en vez de saltar tras cada uno.

### Apuntar

Mantén el botón izquierdo del ratón. `SpringArm.Aiming` lleva la vista, durante *Tiempo de transición al apuntar*, a *Aim arm length*, *Aim shoulder offset* y *Campo de visión al apuntar*, y el personaje se gira hacia donde mira la cámara. El punto rojo es `SpringArm.GetAimPoint()`: el punto bajo la mira, hallado con un rayo desde la cámara más allá del personaje. El haz va hasta él desde la mano del personaje, como debería viajar un disparo, así que los disparos caen donde apunta la mira aunque el arma no esté en la cámara.

## Ajustes ( Inspector, Brazo de cámara )

- **Objetivo**, **Altura del pivote**.
- **Arm length** con **Min** y **Max arm length** ( el alcance del zoom ), **Sensibilidad del zoom**.
- **Guiñada** y **Cabeceo** ( la vista inicial ) con **Min** y **Cabeceo máximo**, **Velocidad de rotación**.
- **Shoulder offset**, **Hombro derecho**, **Height near** y **Height far**, **Cambiar de hombro automáticamente**, **Tiempo de cambio de hombro**.
- **Colisión**, **Radio de la sonda**, **Velocidad de seguimiento**.
- **Aim arm length**, **Aim shoulder offset**, **Campo de visión al apuntar**, **Tiempo de transición al apuntar**.
- **Campo de visión**: 0 conserva el del propio componente Camera.

## Scripts ( C# )

- `SpringArmDemo.cs`: Q cambia de hombro; mantener el botón izquierdo activa `SpringArm.Aiming`, pone la marca en `SpringArm.GetAimPoint()` y estira el haz hasta ella; actualiza la mira y la línea de estado.
- `ThirdPersonPlayer.cs`: el control del personaje que comparten las demos. Con un brazo de cámara en su cámara, lo dirige; sin él, usa su propia cámara orbital.

La clase `SpringArm` también está en Lua y C++ ( Target, ArmLength, Yaw, Pitch, ShoulderOffset, RightShoulder, Aiming, FieldOfView, RotationSpeed, ZoomSensitivity, Orbit, Zoom, SwapShoulder, GetAimPoint ).

## Notas

- La colisión solo barre colisionadores estáticos, así que los cuerpos en movimiento y los personajes no empujan la cámara.
- El brazo solo mueve su cámara en Play; al editar, la cámara se queda donde se puso.
