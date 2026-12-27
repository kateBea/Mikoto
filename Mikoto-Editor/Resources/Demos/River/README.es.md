# Río

Un lago de montaña, un río con una cascada y rápidos, y el mar: ríos como splines, un cauce excavado, una corriente precalculada y barcos que siguen secos por dentro.

Abre `Scene/River.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ), gira la vista con el botón derecho del ratón y sigue el camino hasta el mar.

| Tecla | Qué hace |
| --- | --- |
| **G** | Suelta un flotador delante de ti para ver adónde lo lleva el agua |
| **R** | Empieza de nuevo en el lago |

## En qué fijarse

### El lago

Una superficie para cada tipo de agua: aquí un lago tranquilo, debajo un río y al final el mar. El río se convierte en el lago a lo largo de sus primeros metros. G suelta un flotador: mira adónde lo lleva el agua.

### La cascada

Donde el río cae en picado se rompe en una cortina de agua. "Añadir bruma en los saltos" puso la salpicadura a sus pies.

### Las rocas

La corriente las rodea, da la vuelta detrás de ellas y se acumula delante. Los troncos y los flotadores lo muestran.

### Rápidos

Poco profundos y veloces: el agua salta, se frena y deja espuma. Nada se simula mientras juegas; la corriente es un archivo pequeño.

### Los barcos

Mira dentro, también mientras se balancean. Una *zona seca* alrededor del casco impide que entre el agua.

### Un río es un spline

Sus puntos dicen dónde está el centro del agua y qué anchura tiene. Por todas partes pasa la misma agua, así que corre más donde es estrecho o empinado.

### El cauce

"Excavar el cauce en el terreno" hizo este canal como una capa de edición. Mueve un punto del spline y el cauce lo sigue. Cuidado: aquí el río cae 14 metros.

### Corriente precalculada

"Calcular el flujo" dejó correr el agua río abajo hasta que se estabilizó: rodea las rocas, da la vuelta detrás de ellas y se inclina hacia fuera en las curvas. Los troncos la siguen.

### El mar

El río se ensancha y toma las olas del mar. El barco está seco por dentro: una zona seca impide que el agua entre en su casco.

## Pruébalo en el editor

Selecciona **River**.

- Arrastra un punto de su spline en el viewport; el cauce lo sigue, porque la capa de edición *River* del paisaje usa el mismo spline.
- Cambia *Anchura*, *Profundidad* o *Velocidad*, y luego pulsa **Excavar el cauce en el terreno** y **Calcular el flujo**. El cálculo va en segundo plano y tarda unos segundos.
- **Quitar el flujo calculado** muestra el río tal como lo hacen sus ajustes solos.
- Pon la *vista de depuración* del agua en *Espuma* o *Pendiente*.

## Scripts

- `RiverWalk.cs` muestra lo que dice `Water.Sample` a tu lado: altura, corriente y espuma.
- `Drift.cs` manda troncos y un barco río abajo una y otra vez. La corriente misma viene de la flotabilidad.
- `Moored.cs` mantiene un barco cerca de su sitio.

Las mallas y los sonidos están hechos para esta demo; las imágenes del suelo vienen de *Terrain Workshop*, *GrassFlow Meadow* y *Forest Island*.
