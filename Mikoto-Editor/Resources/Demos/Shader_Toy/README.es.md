# Shader Toy

Un taller al estilo de [ShaderToy](https://www.shadertoy.com): un solo shader a la vez llena toda la vista, y un script le dice qué hora es y dónde está el ratón. No hay escena ni interfaz, solo la imagen.

Pulsa Play. Las **flechas izquierda** y **derecha** recorren los juguetes, **R** empieza uno de nuevo, **Espacio** detiene su tiempo, y el botón izquierdo del ratón es el ratón de ShaderToy. Cambia el texto de un juguete mientras funciona, guárdalo y mira.

## Estaciones

### Playground

Tres anillos de luz en unas pocas líneas. Empieza aquí con algo tuyo.

### Kaleidoscope

El plano se pliega como una estrella de papel, y un fractal dibuja en él sus líneas. Arrastra para girarlo.

### Pipes

Baldosas de Truchet: cada cuadrado tiene los mismos dos arcos, girados hacia un lado o hacia el otro, y juntos forman tuberías sin fin.

### Marbles

Rayos que siguen una fórmula en lugar de una malla, con reflejos y sombras suaves. Arrastra para mirar alrededor.

### Bulb

El Mandelbulb, un fractal en tres dimensiones. Es el juguete más pesado. Arrastra para mirar alrededor.

### Nebula

Un vuelo por un gas que no es más que ruido.

### Ink

Un juguete con memoria. `InkBuffer.slang` lee su propia última imagen por `iChannel0`, la deja fluir y escribe la siguiente; `Ink.slang` la muestra sobre papel. Mantén pulsado el botón izquierdo del ratón y dibuja.

## Escribe el tuyo

1. Abre `Assets/Shaders/Playground.slang` y cámbialo, o cópialo con otro nombre.
2. Escribe un `mainImage` debajo de la línea que incluye `ShaderToy.slang`, igual que en la web.
3. Selecciona *Shader Toy* en la escena y añade el archivo a *Toys*.

Un juguete con buffer tiene un segundo archivo: `Ink.slang` tiene `InkBuffer.slang`, que incluye `ShaderToyBuffer.slang` y va en *Buffers*. Las imágenes de `iChannel1` a `iChannel3` también se eligen en el Inspector.

`ToyInputs.slang` tiene los nombres de GLSL, así que la mayoría de los shaders funcionan tal cual. Algunas líneas necesitan un cambio, porque Slang es más estricto: una constante fuera de una función es `static const`, una variable fuera de una función es `static`, dos vectores se comparan con `all( a == b )`, y las líneas `precision` se quitan. No hay mapas de cubo, sonido, el teclado como textura ni más de un buffer.

La mayoría de los shaders de ShaderToy pertenecen a quien los escribió, y no todas las licencias permiten usarlos en un juego. Mira el principio del shader antes de llevártelo. Los de aquí se escribieron para esta demo y tienen la licencia de Mikoto.

## Archivos

| Archivo | Qué es |
|---|---|
| `ToyInputs.slang` | `iTime`, `iMouse`, `iResolution` y los demás, y los nombres de GLSL |
| `ShaderToy.slang`, `ShaderToyBuffer.slang` | lo que llama a `mainImage` para la imagen y para un buffer |
| `ShaderToy.cs` | el script: le da al shader sus números y lo dibuja con un `RenderPass` |

Los buffers necesitan Vulkan o Direct3D 12. Con Direct3D 11 y OpenGL falta *Ink*, y los demás juguetes tienen colores algo distintos, porque allí la imagen pasa por el mapeo de tonos.
