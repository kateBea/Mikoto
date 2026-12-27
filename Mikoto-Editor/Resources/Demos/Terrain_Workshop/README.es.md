# Taller de terreno

Un paisaje hecho con las propias herramientas del panel Paisaje, con una estación para cada una, y un suelo que cambia mientras juegas.

Abre `Scene/Terrain_Workshop.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ), gira la vista con el botón derecho del ratón y sigue la carretera.

| Tecla | Qué hace |
| --- | --- |
| **T** | Lanza un proyectil; abre un cráter quemado donde cae |
| **G** | Levanta un montículo delante de ti |

## Las estaciones

### Caídas

Un pincel Sculpt con cuatro caídas: suave, lineal, esférica y punta. Falloff dice cuánto del pincel se desvanece, y la forma dice cómo.

### Formas del pincel

Primero una imagen repetida sobre el suelo ( Pattern: ondas ), luego una que da la forma a todo el pincel ( Alpha: rocas ), girada y escalada en cada trazo.

### Sellos

Un clic con una altura para cada uno: un pico, un cráter, un volcán, una mesa y terrazas. [ y ] giran el sello antes de pulsar.

### Erosión

La misma colina tres veces: tal como se estampó, después de que la erosión Thermal dejara resbalar sus laderas, y después de que la erosión Hydro dejara que la lluvia abriera surcos.

### Flatten y Ramp

Flatten llevó este suelo a 12 metros; Ramp lo unió a la carretera, de clic a clic.

### Visibility

Visibility abre el suelo: mira, cae y traza rayos a través de él. Baja por las escaleras al sótano.

### Ocho capas

Franjas de arena, tierra, grava, roca, barro, nieve y suelo quemado entre la hierba. Los pasos cambian con ellas, y las capas con *Relieve* tienen bultos de verdad cerca de la cámara.

### Cráteres

Aquí caen proyectiles durante un rato. Terrain.Sculpt quita el suelo y Terrain.Paint lo quema; tú, la hierba y la colisión lo seguís al momento.

### Taller de terreno

Todo lo de aquí se hizo con las herramientas del panel Paisaje. Sigue la carretera. T lanza un proyectil que abre un cráter y G levanta un montículo delante de ti. La carretera y el río seco son capas de edición: oculta una en el panel y el suelo se cierra otra vez.

## Pruébalo en el editor

Selecciona **Landscape** y abre el panel Paisaje.

- **Capas de edición** ( Manage ): *Road* y *Dry river* son capas de camino que siguen a los dos actores spline, y *Stations* contiene todo lo esculpido. Oculta una, cambia su opacidad o arrastra un punto de *Road spline* en el viewport: el suelo se vuelve a componer con lo que hay debajo.
- **Esculpir**: todas las herramientas de las estaciones. `[` y `]` giran el pincel, Shift lo invierte y Deshacer retira un trazo.
- **Pintar**: las capas, con máscaras por altura y pendiente.

Tus pinceles escriben en la capa de edición seleccionada, así que puedes ocultar *Stations* para empezar desde el suelo desnudo.

## Scripts

- `GroundSteps.cs` pregunta a `Terrain.GetLayer` qué hay bajo los pies y reproduce el sonido de esa capa.
- `ShellThrower.cs` cava con `Terrain.Sculpt` y quema con `Terrain.Paint`. Una profundidad negativa levanta el suelo.
- `RoadCart.cs` sigue el `Spline` de la carretera con `Advance`, que avanza en metros, y se inclina con `Terrain.GetNormal`.

Lo que cambian los scripts dura hasta que la escena se carga de nuevo.

Las imágenes del suelo y los sonidos están hechos para esta demo; las imágenes de hierba y roca vienen de *GrassFlow Meadow* y *Forest Island V2*.
