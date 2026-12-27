# Parque de animación

Una demo de ráster a 1920 x 1080 con un cielo HDR de día y su iluminación correspondiente. Ábrela desde el selector de mundos, pulsa Play y haz clic en la vista de juego.

WASD se mueve respecto a la cámara orbital. Mantén el botón derecho del ratón y arrastra sobre la imagen de Game para girar; usa la rueda para acercar. Mantén Shift al moverte para pasar gradualmente a correr y suéltalo para volver a caminar. Espacio lanza el clip Jump y un salto físico, I activa o quita la IK de los pies y R devuelve al jugador al inicio.

El personaje usa el controlador virtual de Jolt para colisiones, escalones, pendientes y saltos. Ozz aplica restricciones de dos huesos después de la pose animada. El script de los pies explora la geometría de colisión estática y atenúa la restricción mientras el pie se balancea o está en el aire. Compara el apoyo de tobillo y talón con el del actor y aplica solo las diferencias del terreno. En suelo llano la animación no cambia. En suelo irregular, las rodillas usan una guía estable hacia delante y los pies siguen las direcciones medidas; un hijo visual aparte aporta el pequeño desplazamiento de la cadera para alcanzar un escalón más bajo. La cápsula de colisión sigue a la física. Reposo, caminar y correr son transiciones temporizadas entre clips; Laboratorio de personajes muestra lo mismo con un grafo de animación y un espacio de mezcla.

Las demás piezas muestran objetivos del rig unidos a blancos móviles (`LookAt` y `RightHand`), un grafo de animación que pasa solo de reposo a caminar y a correr (`Assets/Animation/Idle Walk Run.mktanimgraph`), reproducción independiente de reposo y flotación, esqueletos con varias mallas y un clip de salto hecho a mano. Deadpool baila el `ymca` importado con todas sus mallas, y Miss Galaxy repite su clip importado `walking`.

El suelo, los escalones y la rampa usan cuadros procedurales del material Surface. El tamaño y el desplazamiento de las casillas usan unidades del mundo, así que las cajas escaladas conservan cuadrados iguales. Abre el material del suelo o de las escaleras para editar los colores, el tamaño, el desplazamiento o la casilla de activación.

Los archivos glTF locales de la demo añaden padres de normalización y remiten a los búferes y texturas originales de los prefabs compartidos. Los recursos de origen y sus licencias siguen en Prefabs; no se copia ningún búfer de malla grande. El personaje y sus materiales están en la carpeta Shared de las demos. Para mover esta demo a otro sitio hay que llevar también Shared y las carpetas Prefabs y Previews del editor.

## Estaciones

### Escaleras e IK de pies

Sube los escalones y baja por la rampa. I activa o quita la IK de pies de dos huesos. El tamaño de los cuadros es constante en el mundo.

### Suelo irregular

Compara cómo se apoyan los pies sobre bloques bajos. El pie que se balancea sale poco a poco de la restricción.

### IK de mirada

El objetivo LookAt del rig sigue el blanco turquesa. El clip de reposo sigue por debajo.

### Alcance de dos huesos

El objetivo RightHand del rig sigue el blanco; el hombro y el codo se doblan para alcanzarlo.

### Controlador y transiciones

Reposo, caminar y correr se turnan con transiciones por tiempo de salida y un fundido de 0,35 segundos. Abre este animador en el grafo de animación.

### Reposo y flotación importados

Dos animadores independientes comparten un modelo. Cada uno reproduce un clip importado distinto.

### Esqueleto compartido

El baile YMCA de Deadpool anima varias mallas con el mismo esqueleto.

### Ciclo de caminar

Miss Galaxy repite su animación importada de caminar con su piel y sus materiales originales.

### Salto hecho a mano

Esta pieza repite el clip de salto hecho a mano. Espacio lleva al jugador a la pose de salto.

## Créditos de los recursos

- Xbot: {"author":"nitwit.friends (https://sketchfab.com/nitwit.friends)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf","title":"Xbot multiple animations"}
- Bee: {"author":"Jakob Henerey (https://sketchfab.com/hellonintendo8)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/bee-d4683f98637745f1a989bb013215c8de","title":"Bee"}
- Deadpool: {"author":"nitwit.friends (https://sketchfab.com/nitwit.friends)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/deadpool-dancing-0257cc47a19f46cd9f1e7dbf61b18dd7","title":"Deadpool Dancing"}
- MissGalaxy: {"author":"Donte_Loves_Art (https://sketchfab.com/Donte_Loves_Art)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/miss-galaxy-32ca79bf7c4043dcbc36d28b22436303","title":"Miss Galaxy"}

Xbot multiple animations de nitwit.friends, CC BY 4.0: https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf

El importador de glTF conserva los nombres de los clips (`Idle`, `Walking`, `Running`, `Jump`). `PlayerXbot.gltf`, solo para el jugador, usa una pista de 372 bytes que quita a Jump la subida de la cadera y conserva la flexión y el aterrizaje. La altura real del salto la pone la física. Los personajes de las piezas mantienen la animación original.

La proyección de los cuadros sigue la normal geométrica de la superficie, así que los límites de altura de las casillas no causan motas en los escalones planos. Las casillas lejanas conservan su filtrado analítico.
