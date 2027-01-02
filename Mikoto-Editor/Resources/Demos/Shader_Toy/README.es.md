# Shader Toy

Un taller al estilo de [ShaderToy](https://www.shadertoy.com): un solo shader a la vez llena toda la vista, y un script le dice qué hora es y dónde está el ratón. No hay escena ni interfaz, solo la imagen.

Pulsa Play. Las **flechas izquierda** y **derecha** recorren los juguetes, **R** empieza uno de nuevo, **Espacio** detiene su tiempo, y el botón izquierdo del ratón es el ratón de ShaderToy. Cambia el texto de un juguete mientras funciona, guárdalo y mira.

## Estaciones

### Playground

Tres anillos de luz en unas pocas líneas. Empieza aquí con algo tuyo.

### Kaleidoscope

El plano se pliega como una estrella de papel, y un fractal dibuja en él sus líneas. Arrastra para girarlo.

### Pipes

Baldosas de Truchet: cada cuadrado tiene los mismos dos arcos, girados hacia un lado o hacia el otro, y juntos forman tuberías sin fin. Arrastra para moverlas.

### Marbles

Rayos que siguen una fórmula en lugar de una malla, con reflejos y sombras suaves. Arrastra para mirar alrededor.

### Bulb

El Mandelbulb, un fractal en tres dimensiones. Arrastra para mirar alrededor.

### Nebula

Un vuelo por un gas que no es más que ruido. Arrastra para mirar alrededor.

### Ink

Un juguete con memoria. `InkBuffer.slang` lee su propia última imagen por `iChannel0`, la deja fluir y escribe la siguiente; `Ink.slang` la muestra sobre papel. Mantén pulsado el botón izquierdo del ratón y dibuja.

### Julia, Mandelbrot y Newton

Tres fractales en el plano. En los dos primeros cada píxel salta según una regla, y su color dice cuánto tardó en escapar; *Mandelbrot* se acerca 14.000 veces y vuelve. *Newton* resuelve una ecuación de cinco respuestas desde cada píxel, y cada respuesta tiene su color. Arrastra en *Julia* y *Newton* para torcer la regla, y en *Mandelbrot* para mover la imagen.

### Menger, Pearls y Coral

Tres fractales en el espacio. *Menger* vuela por un cubo que ha perdido su centro, una y otra vez. En *Pearls* el espacio se pliega y se da la vuelta hasta que unas bolas llenan los huecos entre otras. *Coral* es un conjunto de Julia de cuatro dimensiones, cortado por la mitad. Arrastra para mirar alrededor.

### Tree

Un tronco, y en su punta el mismo árbol dos veces, más pequeño y girado. Arrastra para abrir sus ramas.

### Laser, Room, Gem, Balls, Lantern y Ruins

Trazado de caminos, sin el del motor: cada fotograma sigue uno o dos rayos por píxel, y todos juntos forman la imagen. Empieza con ruido y se limpia mientras miras; al arrastrar, empieza de nuevo.

*Laser* envía luz blanca por prismas, y cada color se dobla a su manera. *Room* es una caja con una lámpara, donde las paredes se tiñen unas a otras. *Gem* es una piedra tallada con su fuego, *Balls* un campo de bolas tras una lente, *Lantern* lanza luz de colores a la niebla, y *Ruins* es un fractal al sol de la tarde. Arrastra para mirar alrededor; en *Laser*, arrastrar hacia los lados gira el primer prisma.

### Flatland, Mirrors, Cradle y Bubbles

Trazado de rayos en movimiento. *Flatland* es la luz en un mundo plano, y el botón izquierdo del ratón es una lámpara en él. *Mirrors* es una caja que devuelve cada rayo hasta treinta veces, *Cradle* es el péndulo de Newton, y los colores de *Bubbles* dependen de lo fina que es su piel. Arrastra para mirar alrededor.

### Lava, Tunnel, Fire y Glass

Una lámpara con cera que se funde, un camino entre luces de neón, llamas y una vidriera. Mantén pulsado el botón izquierdo del ratón: es una gota más en la lámpara, sopla en el fuego y mueve el sol detrás de la vidriera.

### Aurora, Ocean y Rain

Auroras sobre un lago, el mar al atardecer y una ventana mojada ante una calle, donde cada gota es una pequeña lente. Arrastra para mirar alrededor, y limpia la ventana con el botón izquierdo.

### City, Planet y BlackHole

Un vuelo sobre una ciudad de noche, un planeta con mares, nubes y luces en su lado oscuro, y un agujero negro que curva la luz a su alrededor, de modo que el disco de detrás se ve por encima. Arrastra para mirar alrededor.

### Life, Turing y Ripples

Tres juguetes que recuerdan su última imagen, como *Ink*: el *Juego de la vida* de Conway, las dos sustancias que dan sus manchas al leopardo, y un estanque con guijarros. Mantén pulsado el botón izquierdo para sembrar células, echar más sustancia o tocar el agua.

## Escribe el tuyo

1. Abre `Assets/Shaders/Playground.slang` y cámbialo, o cópialo con otro nombre.
2. Escribe un `mainImage` debajo de la línea que incluye `ShaderToy.slang`, igual que en la web.
3. Selecciona *Shader Toy* en la escena y añade el nombre del archivo a *Toys*.

Un juguete con buffer tiene un segundo archivo: `Ink.slang` tiene `InkBuffer.slang`, que incluye `ShaderToyBuffer.slang` y su nombre está también en *WithBuffer*. Las imágenes de `iChannel1` a `iChannel3` también se eligen en el Inspector.

`iDrag` no existe en la web: dice cuánto se ha arrastrado el ratón desde que empezó el juguete. `iMouse` salta al punto donde haces clic; con `iDrag`, la vista sigue desde donde la dejaste.

`ToyInputs.slang` tiene los nombres de GLSL, así que la mayoría de los shaders funcionan tal cual. Algunas líneas necesitan un cambio, porque Slang es más estricto: una constante fuera de una función es `static const`, una variable fuera de una función es `static`, dos vectores se comparan con `all( a == b )`, y las líneas `precision` se quitan. No hay mapas de cubo, sonido, el teclado como textura ni más de un buffer.

La mayoría de los shaders de ShaderToy pertenecen a quien los escribió, y no todas las licencias permiten usarlos en un juego. Mira el principio del shader antes de llevártelo. Los de aquí se escribieron para esta demo y tienen la licencia de Mikoto.

## Archivos

| Archivo | Qué es |
|---|---|
| `ToyInputs.slang` | `iTime`, `iMouse`, `iResolution` y los demás, y los nombres de GLSL |
| `ShaderToy.slang`, `ShaderToyBuffer.slang` | lo que llama a `mainImage` para la imagen y para un buffer |
| `ShaderToy.cs` | el script: le da al shader sus números y lo dibuja con un `RenderPass` |

Los buffers necesitan Vulkan o Direct3D 12. Con Direct3D 11 y OpenGL faltan los juguetes con buffer, y los demás tienen colores algo distintos, porque allí la imagen pasa por el mapeo de tonos.
