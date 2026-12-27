# Taller de prefabs

Un personaje guardado como prefab y tres copias de él en la escena.

Pulsa Play y camina con WASD. **Tab** pasa al siguiente personaje; la cámara va contigo.

## Estaciones

### Un prefab es una jerarquía

Selecciona una raíz verde en la jerarquía y ábrela: un controlador, un modelo y sus mallas con esqueleto, todos actores corrientes. Cada copia tiene sus propios ID y se mueve por su cuenta; las mallas y los materiales existen una sola vez.

### Crear, guardar y colocar

Haz clic derecho en cualquier raíz y elige *Save hierarchy as prefab*. El archivo puede ir en cualquier sitio dentro de `Assets`. Haz doble clic en él en el explorador de contenido, o arrástralo a la escena, para obtener otra copia.

### Manejar e inspeccionar

Solo un personaje a la vez escucha las teclas, y la cámara le pertenece. **I** apoya los pies en el suelo irregular o los deja.

### Trabajar con instancias

*Prefab instance*, en el Inspector, dice de qué archivo salió una copia. Lo que cambias en una copia se queda en esta escena. *Save hierarchy as prefab* sobre el mismo archivo lo cambia para las copias nuevas; *Unpack* corta el vínculo y conserva todos los actores.

## Pruébalo en el editor

1. Abre `Assets/Prefabs` en el explorador de contenido y arrastra *Character_Controller* a la escena.
2. Pulsa Play: Tab llega ahora también al nuevo.
3. Cambia una copia en el Inspector. Las demás se quedan como están.
