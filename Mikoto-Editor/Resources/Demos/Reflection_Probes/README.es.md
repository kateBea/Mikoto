# Sondas de reflejos

Sondas de reflejos para interiores y reflejos locales: sondas de caja y de esfera, corrección de paralaje, fusión entre sondas y actualización en tiempo real o por script.

Abre `Scene/Reflection_Probes.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón. Las sondas capturan al cargar la escena, así que los reflejos aparecen tras unos fotogramas.

## Estaciones

### Una sonda de caja

Una sala cerrada con paredes roja y azul, una tira de luz y un suelo casi de espejo. Su sonda es una caja sobre la sala ( *Forma: Box* ). El suelo, la esfera cromada y el bloque lacado reflejan la sala, no el cielo. *Corrección de paralaje* proyecta cada rayo reflejado sobre la caja proxy de la sonda, así que los reflejos se quedan en las paredes al caminar. Selecciona la sonda para ver sus volúmenes en el viewport: azul es la influencia ( donde las superficies la usan ), blanco el proxy ( la forma sobre la que proyecta ) y la cruz, el punto de captura.

### Sin sonda

La misma sala sin sonda: todos los reflejos recurren al cielo, que brilla en el suelo de un interior. Los reflejos de interior necesitan capturas de interior.

### Corrección de paralaje desactivada

Otra vez la primera sala con *Corrección de paralaje* desactivada: el cubo se trata como si estuviera infinitamente lejos, igual que el cielo, así que los reflejos se deslizan al moverte y no encajan con las paredes. Eso va bien para sondas grandes de exterior.

### Tiempo real, cada fotograma

Una sonda de esfera ( *Modo: Tiempo real*, *Actualización: Cada fotograma*, *Reparto en fotogramas: Sin reparto* ) captura las seis caras en cada fotograma, así que la esfera cromada sigue al tótem giratorio sin retraso. Cada cara dibuja la escena una vez más, aquí seis por fotograma, así que conviene que las sondas en tiempo real sean pocas y pequeñas ( aquí 128 ). Cambia *Reparto en fotogramas* para comparar: *Caras por separado* captura una cara por fotograma y actualiza el reflejo tras las seis ( lo más barato, unos seis fotogramas de retraso ); *Refiltrar cada cara* también captura una por fotograma, pero actualiza el reflejo en todos.

### Tiempo real, por script

*Actualización: Via scripting*: la sonda solo captura cuando un script lo pide. `ProbeRefresher.cs` mueve el bloque cada tres segundos y luego llama a `ReflectionProbe.RenderProbe()`. Entre movimientos el reflejo se queda quieto y no cuesta nada.

### Rugosidad

Una sonda de 512 sobre cinco esferas de acero, de espejo a rugosa. Cada mip del cubo de la sonda está prefiltrado para una rugosidad, como el del cielo, así que las esferas más rugosas leen mips más borrosos.

### Fusión

Una sonda de caja amplia ( prioridad 0, sin corrección de paralaje ) cubre el patio, con la esfera cromada y el charco, hasta las paredes delanteras de las salas. Las sondas de las salas tienen prioridad 1: dentro de una sala gana la suya, y alrededor de cada puerta se funde con la del patio a lo largo de su *Distancia de fusión*. La sala 2 está fuera de todas las sondas, por eso ve el cielo.

## Actores estáticos

La casilla *Estático* a la derecha del nombre de un actor ( la marca Static de Unity ) dice que no se mueve durante el juego. Las sondas precalculadas solo capturan actores estáticos: aquí lo son las paredes, los suelos, los postes y los letreros, mientras que las esferas, los bloques y el jugador no, así que no dejan un fantasma en las sondas de las salas ( un objeto dentro de una sonda se proyectaría sobre el suelo como una copia emborronada ). Las sondas en tiempo real capturan todo, y por eso el tótem y el bloque del script aparecen en las estaciones 4 y 5.

## Ajustes ( Inspector, Reflection probe )

- **Forma**, **Proxy** e **Influence**: la caja o esfera sobre la que proyecta y el volumen donde las superficies la usan ( normalmente algo mayor, para que la fusión termine fuera de las paredes ).
- **Distancia de fusión**: los metros dentro de la influencia en los que aparece gradualmente.
- **Prioridad**: donde se solapan sondas se usa antes la más alta; a igualdad, la de menor volumen.
- **Modo**: *Precalculada* captura una vez al cargar; *Tiempo real* sigue *Actualización*: *Al cargar*, *Cada fotograma* o *Via scripting*, y *Reparto en fotogramas* ( *Caras por separado*, *Refiltrar cada cara*, *Sin reparto* ).
- **Resolución** ( 128, 256, 512 por cara ), **Desplazamiento de captura**, **Near** y **Plano lejano**, **Intensidad**.
- **Capturar ahora** vuelve a capturar la sonda en el editor, por ejemplo después de mover cosas a su alrededor.

## Scripts ( C# )

- `Spinner.cs`: gira y mece el tótem para la sonda en tiempo real.
- `ProbeRefresher.cs`: mueve el bloque y llama a `ReflectionProbe.RenderProbe()` después de cada movimiento.
- `ThirdPersonPlayer.cs`: el control del personaje y la cámara orbital que comparten las demos.

La clase `ReflectionProbe` también está en Lua y C++ ( Mode, RefreshMode, TimeSlicingMode, Intensity, Importance, BlendDistance, BoxProjection, Size, RenderProbe ).

## Notas

- Las sondas son solo especulares: la luz ambiental difusa sigue viniendo del cielo.
- Las capturas no usan reflejos en espacio de pantalla, pero sí ven las sondas ya capturadas, así que los reflejos de reflejos se van formando en varias capturas.
- Las sondas precalculadas se capturan al cargar la escena; aún no se guardan en disco.
