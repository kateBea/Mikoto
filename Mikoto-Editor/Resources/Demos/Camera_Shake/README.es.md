# Vibración de cámara

Vibraciones de cámara y alabeo: vibraciones colocadas en el mundo, patrones, vibraciones lanzadas desde scripts y giros laterales de la vista.

Abre `Scene/Camera_Shake.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón. Las vibraciones solo mueven la vista, después de que todo lo demás haya colocado la cámara, así que el actor de la cámara, su brazo y lo que el juego lee de ella no se mueven. Todos los scripts están en `Assets/Scripts/CSharp`.

## Estaciones

### Distancia

( `ImpactRange.cs`, en *Range control* ). Los proyectiles caen por el campo uno tras otro. Cada punto de impacto tiene una **Fuente de vibración de cámara** que el script reproduce ( `CameraShakeSource.Play()` ). Una fuente sacude la cámara del todo dentro de su *Radio interior* ( aquí 6 m ), nada más allá de su *Radio exterior* ( 32 m ), y entre medias según `( 1 - x ) ^ Falloff`. Ponte al principio y los impactos cercanos sacuden la vista mientras los lejanos apenas la mueven; camina campo adentro y se invierte. El HUD muestra a qué distancia de la cámara cayó el último.

### Patrones

( `ShakePad.cs`, en cada placa ). Ponte en una placa para reproducir la vibración de su fuente; al bajar se desvanece según su *Salida* ( `CameraShakeSource.Stop()` ). Cada una muestra una manera de construir una vibración con capas:

- **Handheld**: una capa de *Ruido Perlin*, lenta y pequeña, el vaivén de una cámara en la mano;
- **Ship deck**: una capa de *Ola* de senos lentos, sobre todo en alabeo y altura;
- **Recoil**: una capa de *Fotogramas clave*, una patada hacia arriba y atrás que se asienta, cuatro veces por segundo, con un breve estrechamiento del campo de visión;
- **Earthquake**: dos capas sumadas, ruido rápido sobre una ola lenta. Selecciona una placa y edita sus capas en el Inspector mientras juegas: los cambios se notan la próxima vez que la pises.

### Desde los scripts

( `ShakeDemo.cs`, en la cámara, y `LandingShake.cs`, en el jugador ). Pulsa **1**, **2** o **3** en cualquier sitio para una sacudida ligera, firme o fuerte: `CameraShake.Play( intensity, duration )` reproduce la vibración por defecto sin ninguna fuente, así que llega a la cámara esté donde esté. **0** detiene todas ( `CameraShake.StopAll()` ). Sube a la torre y salta: caer desde más de 1,3 m sacude la vista, más fuerte cuanto más alto era.

### Alabeo

( `ShakeDemo.cs` ). Mantén **Z** o **C** para inclinar la vista a la izquierda o a la derecha con el *Alabeo* del brazo ( `SpringArm.Roll` ); **X** la nivela. Luego entra en la sala torcida: está inclinada 18°, y mientras miras hacia el fondo el script inclina la vista lo mismo, así que la sala parece recta y el resto del mundo se ladea. Las vibraciones añaden su propio alabeo encima.

## Crear una vibración

Añade una **Fuente de vibración de cámara** a un actor ( Add Component › Rendering ). Su *Shake* tiene una duración ( 0 sigue hasta que se detiene ), una entrada y una salida graduales, y capas. Las capas de ruido y de ola toman amplitud y frecuencia por eje: posición en metros a lo largo de la derecha, arriba y atrás de la vista, rotación en grados de cabeceo, guiñada y alabeo, y el campo de visión en grados. Las capas de fotogramas clave toman claves de esos mismos tres y se repiten. *Reproducir al iniciar* arranca la vibración con Play. Durante el juego, **Reproducir** y **Detener**, en el Inspector, la prueban en la vista de juego.

La cámara del editor también se inclina: con el botón derecho del ratón pulsado, **Z** y **C** la inclinan y **X** la nivela.
