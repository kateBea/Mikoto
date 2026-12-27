# Calcomanías

Calcomanías proyectadas sobre cualquier superficie: orden, canales, fundidos, calcomanías creadas al vuelo, huellas, emisión, terreno, calcomanías con padre, de malla y de material, atlas y animaciones por fotogramas.

Abre `Scene/Decals.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón. El botón izquierdo deja un agujero de bala donde mira la cámara; Q deja una marca de quemado.

## Estaciones

### Orden

Un muro de hormigón con dos carteles, un grafiti y suciedad, superpuestos por orden ( de 0 a 3 ). Cada calcomanía cambia solo sus canales: el grafiti, el color y la rugosidad; los carteles, también las normales. El material del panel de acero pulido no recibe calcomanías ( Inspector del material, *Recibir calcomanías: None* ), así que el grafiti y la suciedad se cortan en su borde.

### Canales

Charcos sobre adoquines. Uno solo tiene los canales de normal y rugosidad ( albedo mix 0 ): los adoquines conservan su color y se vuelven brillantes, con anillos de lluvia de un atlas animado de 4 x 4 ( *Frames: Grid* ) por encima. El otro también oscurece el color.

### Fundidos

Una calcomanía de franjas de peligro sobre unas escaleras y otra sobre una esfera. El fundido por ángulo oculta las franjas en las caras que no miran a la proyección ( contrahuellas, lados de la esfera ); el de profundidad suaviza los extremos de la caja. Selecciona una en el editor para ver su caja; arrastra los cuadrados de sus caras para cambiar el tamaño ( Shift mantiene el centro, Ctrl ajusta a 10 cm ).

### Calcomanías creadas al vuelo

Un centinela dispara a una pared y `Decals.Spawn` deja agujeros de bala. La reserva guarda 160 y reutiliza la más antigua; cada una se desvanece al final de su vida. Tus disparos usan la misma reserva ( `DecalGun.cs` ). La pegatina rosa de encima camina con dos fotogramas de la hoja de personajes de Kenney ( *Frames: Sprite sheet*, el XML de TexturePacker de la demo Sprites 2D ).

### Huellas y capas

Un personaje camina en círculo y deja una huella a cada paso, con una calcomanía de sombra como hija. Las mallas con esqueleto no reciben calcomanías por defecto ( capas de calcomanía ), así que ninguna cae sobre el cuerpo.

### Emisión

Un mapa de emisión y su intensidad hacen brillar el letrero, antes de la iluminación, como cualquier canal; la luz puntual añade su resplandor.

### Calcomanías con padre

Un carro va y viene por una vía; su insignia y su sombra son actores hijos y se mueven con él.

### Calcomanías de malla y de material

El marco de una puerta son mallas finas puestas como calcomanías de malla ( Inspector, Mesh, *Calcomanía de malla* ), acercadas al ojo en profundidad para que queden sobre la pared sin parpadeos y sin proyectar sombra. Los lados son *Mezclado*: se dibujan iluminados con las superficies transparentes, y el Blend de su material deja ver la pared entre la pintura desconchada. La parte de arriba es *DBuffer*: cambia solo los canales marcados ( color, rugosidad, metalicidad ) de la pared de debajo, que conserva sus normales y su iluminación. El óxido del pilar derecho es una calcomanía de material: su recurso nombra un material de superficie ( `Rust_Decal.mktmtl` ), evaluado en el espacio de la calcomanía y dibujado por el DBuffer. Los dos tipos de DBuffer son solo para ráster.

### Calcomanías en el terreno

Una carretera por un terreno pequeño: asfalto, línea central discontinua y marcas de neumáticos, tres cajas largas repetidas a lo largo. *Capas de calcomanía* y *Recibir calcomanías* del terreno ( Terrain, Layers ) eligen cuáles caen en él y qué cambian.

### Compara con el trazador de rutas

Ajustes del proyecto > Renderizador > Path Tracing dibuja la escena de nuevo: la misma función de calcomanías se ejecuta en cada impacto de rayo, así que los reflejos, la iluminación global y el trazador de rutas las muestran todas. Las calcomanías de malla se trazan como las mallas que forman sus materiales, sin el ajuste de profundidad del ráster.

Para ver cómo se reparten, elige *Clústeres de calcomanías: mapa de calor* o *Superposición* en el menú de salida de render del viewport: los clústeres azules tienen pocas, los rojos están llenos y las rayas magenta marcan los que tienen más calcomanías de las que caben en su lista. El panel Estadísticas muestra el máximo de calcomanías en un clúster y cuántos están llenos.

## Scripts ( C# )

- `DecalGun.cs`: dispara por donde mira la cámara con `Physics.RaycastStatic` y crea una calcomanía en el impacto con `Decals.Spawn`.
- `Sentry.cs`: dispara a puntos al azar de la pared y muestra `Decals.Count` y `Decals.Capacity`.
- `Walker.cs`: mueve al personaje por su círculo y crea una huella por paso en el suelo, bajo cada pie.
- `Shuttle.cs`: lleva el carro de un lado a otro con suavidad.
- `ThirdPersonPlayer.cs`: el control del personaje y la cámara orbital que comparten las demos.

## Recursos y créditos

- Los recursos de calcomanía están en `Assets/Decals` ( `.mktdecal` ). Crea los tuyos en el explorador de contenido ( Crear > Decal ) o arrastra uno a una superficie en el viewport.
- Las texturas de calcomanía de `Assets/Textures/Decals` se generaron por script para esta demo.
- Los carteles usan sprites del New Platformer Pack de Kenney ( CC0, www.kenney.nl ), en `Assets/ThirdParty/Kenney/NewPlatformerPack` con su licencia.
