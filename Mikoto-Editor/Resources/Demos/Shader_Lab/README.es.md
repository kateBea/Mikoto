# Laboratorio de shaders

Shaders que pertenecen al proyecto, no al motor: pájaros que vuelan en la tarjeta gráfica, un muro que está vivo, un lienzo para pintar, un visor nocturno, una cámara térmica y un escáner láser.

Pulsa Play y vuela por la escena. Apunta con el centro de la vista al lienzo y mantén el botón izquierdo del ratón para pintar; haz lo mismo en el muro para lanzar células. **B** asusta a los pájaros y **H** enciende la cámara térmica.

Cada shader es un texto corto en `Assets/Shaders`. Cambia uno mientras el juego corre, guárdalo y mira.

## Estaciones

### Pájaros

8.000 pájaros, y ni un actor entre ellos. `Flock.slang` los ordena en una cuadrícula, para que cada uno mire solo a sus vecinos, y los mueve; `Birds.slang` dibuja cada pájaro con cuatro triángulos, sin malla. El script los escribe una vez y después solo dice cuánto tiempo ha pasado.

Vuela hacia la bandada o pulsa **B**.

### Muro vivo

El *Juego de la vida* de Conway en 256 × 160 células. Dos texturas se turnan: un shader de cómputo lee una y escribe la otra. Mantén el botón izquierdo del ratón y mira al muro para lanzar células.

### Lienzo

Una textura que conserva lo que se escribe en ella. `Brush.slang` pinta desde donde estaba el pincel hasta donde está ahora, con las líneas de sus cerdas; `Canvas.slang` muestra la pintura y un anillo donde el pincel la tocaría.

### Cuarto oscuro

Un efecto de pantalla no necesita script. `NightVision.slang` tiene un struct que implementa `IScreenEffect`; el material *Night Vision* lo nombra, y un volumen de posprocesado en esta sala usa el material. Sus miembros son deslizadores en el Inspector, porque el shader les da un rango.

Entra rodeando la pantalla.

### Cosas calientes

**H** enciende una cámara térmica en todas partes. Es un pase propio en el fotograma: un paso reúne calor a partir de la profundidad y las normales de la escena, dos lo difuminan a la mitad de tamaño y otro lo coloca sobre la imagen. El script declara lo que lee y escribe cada paso; el motor hace lo demás.

El hielo de la mesa quita calor.

### Escáner

Un escáner que manda 40.000 rayos por segundo a través de la escena, con el trazado de rayos de la tarjeta gráfica. Donde terminan se dibuja como un pequeño modelo de todo el lugar, sobre la mesa. Vuela por delante del escáner: un visitante no tiene cuerpo, pero los pájaros tampoco, así que ninguno aparece.

En una tarjeta gráfica sin trazado de rayos se queda a oscuras.

## Pruébalo

1. Abre `Assets/Shaders/Birds.slang` con doble clic. El panel *Shaders* muestra sus parámetros, su texto y una vista previa.
2. Pulsa *Editar*, cambia `color` y guarda mientras el juego corre. Los pájaros cambian al momento.
3. Escribe algo mal. El error sale en el panel, con su línea, y los pájaros siguen como estaban.

Los shaders nuevos se crean en el explorador de contenido: *Crear > Shader*.

## Archivos

| Shader | Qué es |
|---|---|
| `Flock.slang`, `Life.slang`, `Brush.slang` | shaders de cómputo que despacha un script |
| `Birds.slang`, `LifeWall.slang`, `Canvas.slang` | shaders de vértices y píxeles para `Graphics.DrawProcedural` |
| `NightVision.slang` | un efecto de pantalla de un material de posprocesado |
| `Heat.slang`, `HeatBlur.slang`, `HeatOverlay.slang` | los pasos del `RenderPass` de la cámara térmica |
| `Scan.slang`, `ScanModel.slang` | rayos por la escena y los puntos que encuentran |
| `Bird.slang`, `Board.slang` | lo que comparten otros dos |

Los shaders de un proyecto necesitan Vulkan o Direct3D 12. Con otra API gráfica sus estaciones se quedan vacías.
