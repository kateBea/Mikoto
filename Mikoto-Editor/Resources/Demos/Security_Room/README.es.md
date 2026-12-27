# Sala de seguridad

Una pared de pantallas con cámaras en directo, y un juego que se graba a sí mismo en un archivo de vídeo y lo reproduce.

Abre `Scene/Security_Room.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón. La puerta de la derecha lleva al patio, donde tú mismo pasas por delante de las cámaras.

| Tecla | Qué hace |
| --- | --- |
| **1** a **4** | Ponen esa cámara en el monitor principal |
| **L** | Cambia el aspecto del monitor principal: ninguno, LCD, pared de LED, CRT |
| **V** | Empieza o termina de grabar lo que ves |
| **P** | Reproduce la última grabación en la pantalla de reproducción |

## Las pantallas de las cámaras

Cada pantalla de la pared es un plano con un componente **Camera capture** ( *Textura de render* en el Inspector ): muestra lo que ve la cámara de otro actor. Las cuatro pantallas pequeñas dibujan 10 imágenes por segundo a 720p, como los grabadores de seguridad reales; el monitor principal dibuja 30. Cada imagen es una vista completa de la escena, así que lo que cuestan son las imágenes por segundo.

El aspecto de la imagen lo da un **material de vídeo**, el mismo recurso que usa un reproductor de vídeo: `CRT_Monitor.mktmtl` da a las pantallas pequeñas líneas de barrido y un cristal curvo, `Main_Monitor.mktmtl` es un LCD plano, y su *Mode* también podría hacer de la imagen un cartel impreso iluminado por la sala. `SecurityDesk.cs` cambia el monitor principal mientras juegas con `CameraCapture.Camera` y `CameraCapture.Look`; esos cambios son solo de esa pantalla y no se guardan.

## Grabar

`Recorder.Start( file, frameRate, quality )` graba lo que el jugador ve y oye en un archivo MP4 ( H.264 y AAC ), codificado por la GPU mientras el juego sigue. `Recorder.Stop()` lo completa. Los archivos están en la carpeta `Recordings` del proyecto y se pueden ver en cualquier reproductor. **P** da el último a la pantalla de reproducción, un `VideoPlayer` normal.

La lámpara roja del patio parpadea y pita cada dos segundos, en el mismo instante ( `Beacon.cs` ). Reproduce una grabación y fíjate en ambos: siguen juntos por larga que sea.

Para grabar hace falta una GPU con codificador H.264. `Recorder.IsSupported` dice si lo hay; si no, *Try it* lo indica y las pantallas funcionan como antes. El botón de grabar de la vista de juego crea el mismo tipo de archivo sin script.

## Estaciones

### Cámara 4

Mira a la pared de pantallas, incluida la suya. Una pantalla que se ve a sí misma muestra su última imagen, así que la sala se repite dentro de ella. Sal por la puerta y pasa por delante de las cámaras para verte.

## Scripts

`SecurityDesk.cs` tiene las teclas, `SweepCamera.cs` gira dos de las cámaras, `BackAndForth.cs` mueve a los guardias y la caja de la grúa, y `Beacon.cs` es la lámpara. Están en `Assets/Scripts/CSharp`.
