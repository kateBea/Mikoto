# Estados del mar

Calma, brisa y tormenta en tanques uno al lado del otro, un cuarto tanque en el que tú cambias el tiempo, y unas escaleras que bajan bajo la superficie.

Abre `Scene/Sea_States.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón.

| Tecla | Qué hace |
| --- | --- |
| **1** a **4** | Calma, brisa, marejada y tormenta en el tanque del tiempo, a lo largo de diez segundos |
| **5** | Un estado del mar guardado como recurso: `Assets/Seas/Old swell.mktsea` |
| **Q**, **E** | Giran el viento del tanque del tiempo |

## En qué fijarse

- **La espuma** aparece donde las crestas se pliegan y se queda detrás hasta desvanecerse.
- **Olas largas y cortas**: las largas corren en paralelo, las cortas se abren en abanico. Compara la brisa con la tormenta.
- **La luz** atraviesa las crestas finas cuando miras hacia el sol.
- **Las salpicaduras** saltan de las crestas que rompen cerca de ti; el mar en calma no tiene.
- **Las escaleras** del tanque en calma: ninguna pared contiene el agua, solo dos *zonas secas*. Mira hacia arriba, a la superficie, y hacia el agua.
- **Los barcos** siguen secos por dentro mientras se balancean.

## Estaciones

### Calma

3 m/s de viento y casi sin mar de fondo: ondas que atrapan la luz, sin espuma. Las escaleras bajan bajo la superficie: una zona seca impide que entre el agua, sin ninguna pared.

### Brisa

9 m/s. Las primeras crestas blancas, y espuma que queda detrás de ellas hasta desvanecerse. El agua nueva empieza así.

### Tormenta

22 m/s a lo largo de 300 km de mar, y debajo un viejo mar de fondo. Las olas largas corren en paralelo, las cortas en todas direcciones. La espuma forma vetas y saltan gotas de las crestas.

### Cambia el tiempo

Elige el tiempo en *Try it* o con las teclas 1 a 5: calma, brisa, marejada, tormenta y un estado del mar guardado como recurso ( `Assets/Seas/Old swell.mktsea` ). Q y E giran el viento. Un cambio tarda diez segundos y las olas siguen sin cortes ( Water.BlendTo ).

### Bajo el mar

Estás bajo el agua, y está seco: una DryArea recorta a la vez la superficie, el aspecto submarino y la flotabilidad. Sal de ella y estarás en el mar.

## Pruébalo en el editor

- Abre el panel **Agua** ( Renderizado ) y selecciona un tanque: cambia su estado del mar, mira el perfil de las olas, o muestra la altura, la pendiente, la espuma o las cascadas en lugar del sombreado.
- Con un tanque seleccionado, arrastra las puntas de las flechas *Wind* y *Swell* en el viewport.
- En el Inspector, **Look** ofrece agua clara, de océano, de lago y turbia. Guarda tu propio tiempo con **Guardar como...**; se convierte en un archivo `.mktsea`.

## Scripts

- `WeatherStation.cs` cambia el tiempo con `Water.BlendTo` y `Water.BlendToAsset`.
- `Buoy.cs` pregunta por la superficie a `Water.Sample` y flota sobre ella, sin física.
- `WaveGauge.cs` mide las olas delante de cada cubierta.
- `Moored.cs` sujeta los barcos, que flotan mediante la física.

Las mallas y los sonidos están hechos para esta demo.
