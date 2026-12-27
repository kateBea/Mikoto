# Contornos

El componente Outline: líneas alrededor de actores para objetos recogibles, blancos y unidades seleccionadas, dibujadas a través de lo que tienen delante o tapadas por ello.

Abre `Scene/Outlines.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ), gira la vista con el botón derecho del ratón y haz clic en las cosas con el izquierdo. Los contornos se ven también en la vista de escena, sin Play; solo lo necesitan los que cambian los scripts.

## Estaciones

### Color y anchura

Tres contornos, de 2, 6 y hasta 16 píxeles de ancho. La anchura del tercero la mueve un script.

### Grupos

La misma torre de bloques dos veces. A la izquierda todos los bloques tienen el grupo 4, así que una sola línea rodea la torre. A la derecha cada bloque tiene su propio grupo.

### Jerarquía

El contorno del carro abarca las ruedas y la carga. El farol tiene un Outline propio, naranja. La bandera tiene uno apagado, lo que impide que el del carro la cubra.

### Detrás de un muro

La patrulla sigue marcada donde el muro la tapa. Haz clic en el muro: la línea se vuelve tenue detrás de él, luego se oculta y luego vuelve a ser como antes.

### Al alcance

Acércate: las líneas aparecen y se ensanchan ( Outline.Width, Outline.Color ).

### Unidades seleccionadas

Señala una unidad y tendrá su propia línea blanca. Haz clic en unidades para seleccionarlas: comparten un grupo, así que las que se superponen en pantalla reciben una sola línea.

### Detrás de objetos

La misma bola y el mismo bloque detrás de un muro bajo, tres veces, con **Detrás de objetos** en 1, 0.3 y 0. El muro nunca recibe una línea a lo largo de su borde.

### Añadidos durante el juego

Cada clic en la consola añade un Outline a la siguiente caja; el cuarto los quita todos.

### Qué puede rodear

Texto y un personaje animado, además de las mallas de las otras estaciones.

## Notas

- **Grupo** es un número cualquiera. Donde se tocan dos grupos, la línea del número mayor queda encima.
- **Anchura** está en píxeles de la imagen renderizada, de 1 a 64, así que una línea es igual de ancha de lejos que de cerca.
- **Detrás de objetos** dice con qué fuerza se ve la línea donde hay algo delante, de 0 ( oculta ) a 1 ( a través de todo, el valor por defecto ). Los objetos transparentes no cuentan como algo delante, ni tampoco lo que está a menos de unos 5 cm.
- En un grupo con colores distintos, cada actor conserva el suyo en su parte de la línea.
- Un contorno abarca todos los actores que están por debajo del suyo, salvo los que tienen un Outline propio.
- La selección del editor va aparte: un actor seleccionado muestra las dos líneas.
- El renderizador de compatibilidad no tiene **Detrás de objetos**: marca la parte visible del actor.
- El componente está en Add Component > Renderizado.

## Scripts

`Assets/Scripts/CSharp` tiene `OutlinePulse` ( 1 ), `Turning` ( 3 ), `Patrol` y `WallSwitch` ( 4 ), `ProximityOutline` ( 5 ), `Selectable` ( 6 ), `OutlineConsole` ( 8 ) y el jugador compartido.
