# Partículas de malla

Partículas que nacen en la superficie de una malla, quieta o animada, y efectos cuyos valores cambian los actores y los scripts.

Abre `Scene/Mesh_Particles.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón. Todos los scripts están en `Assets/Scripts/CSharp`.

## Estaciones

### Superficie o vértices

La misma caja dos veces. *Posición en malla* en *Superficie* reparte las partículas por igual sobre el área, así que los lados largos reciben más que los extremos. En *Vértices* nacen solo en las esquinas.

### Normales de la superficie

*Velocidad inicial* en modo *Normal de la superficie* manda las partículas directamente lejos de donde nacieron: la corona del sol. La cáscara del conejo está quieta; *Offset along normal* la mantiene a 12 cm de la piedra.

### Mallas animadas

Las llamas siguen la piel del corredor en su pose actual. Están en un actor propio cuyo *Origen de la malla* es el corredor; si el origen tiene varias mallas, se usa la más grande. Las llamas se simulan en la GPU y las volutas del caminante en la CPU.

### Parámetros de usuario

( `ElementSwitch.cs` ). Todos los conejos usan el mismo efecto, que expone *Rate*, *Size*, *Tint* y *Rise*. Los tres pequeños tienen sus propios valores en el Inspector, sin ningún script. Las teclas **1** a **4** convierten el grande en fuego, hielo, veneno o luz arcana con `ParticleSystem.SetFloat`, `SetColor` y `SetVector`.

### Convertida en polvo

( `VanishingStatue.cs` ). **G** lanza una ráfaga de 9.000 granos sobre la superficie de la estatua y la oculta debajo; **G** otra vez la trae de vuelta.

**Q**, en cualquier sitio, te envuelve en un aura que nace en tu propia malla animada ( `PlayerAura.cs` ); solo cambia el *Rate* del efecto.

## Crear uno

Añade un **Efecto de partículas** a un actor con malla y edítalo. En la pila *Nacimiento de partículas*, añade *Posición en malla* y quita *Ubicación por forma* ( la última de las dos coloca la partícula ). Para llamas que se alejan de la superficie, pon *Velocidad inicial* en *Normal de la superficie*. Para emitir desde otro actor, elígelo como *Origen de la malla* en el Inspector, que también nombra la malla encontrada.

## Recursos

El cielo es el de Prefab Playground. Las texturas de partículas son del Particle Pack de Kenney, de la demo Particle Museum, y `Arcane.wav`, `Reform.wav` y `Aura.wav` son efectos de sonido de Kenney ( https://kenney.nl ), todo CC0. Los demás sonidos se generaron para esta demo.
