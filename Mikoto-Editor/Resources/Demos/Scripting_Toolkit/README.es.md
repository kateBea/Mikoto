# Herramientas de scripting

Herramientas que usan los scripts mientras creas un juego: dibujo de depuración, etiquetas, capas y añadir componentes durante la partida.

Abre `Scene/Scripting_Toolkit.mktscn` y pulsa Play. Camina con WASD ( Shift corre, Espacio salta ) y gira la vista con el botón derecho del ratón. *Try it* muestra lo que ve el script de cada estación. Todos los scripts están en `Assets/Scripts/CSharp`; las mismas llamadas existen en Lua y C++ ( mira las tablas de `Scripting.md` ).

## Ajustes del proyecto

*Ajustes del proyecto › Etiquetas y capas* contiene las etiquetas y los nombres de capa de este proyecto. Además de las etiquetas habituales de Unity tiene **Pickup**, **Hazard** y **Crate**, y llama **Glass** a la capa 2 y **Targets** a la capa 3. La capa 0 ( Default ) y la capa 1 ( Ignore Raycast ) vienen incluidas. Selecciona un actor para ver su etiqueta y su capa bajo el nombre en el Inspector.

## Estaciones

### Dibujo de depuración

( `DebugScanner.cs`, en *Scanner / post* ). Un abanico de rayos gira alrededor del poste. En cada fotograma los lanza con `Physics.Raycast` y los dibuja: `Debug.DrawLine` en verde hasta un impacto, con un punto de `Debug.DrawSphere` ahí, y `Debug.DrawRay` en rojo a todo su largo si falla. `Debug.DrawBox` marca la cabeza del escáner. Las líneas sin duración solo duran el fotograma en que se dibujaron, así que el script las dibuja en todos. Tu rastro es distinto: un `DrawSphere` cada 0,4 s con una duración de 4 segundos, así que cada miga desaparece sola. Las líneas solo se ven en el editor; un juego compilado las omite.

### Etiquetas

( `TagRadar.cs`, en *Tag radar* ). Los orbes brillantes llevan la etiqueta *Pickup* y los bloques rojos, *Hazard*. En cada fotograma `Actor.FindActorsWithTag( "Pickup" )` encuentra los orbes que quedan: a los que están a menos de 9 m les llega una línea de radar desde tu pecho, y al tocar uno lo recoges ( `Actor.Destroy` ). Los bloques rojos son sólidos: `Physics.OverlapSphere` a tu alrededor devuelve lo que tocas, y `CompareTag( "Hazard" )` separa los peligros. Al propio jugador se le encuentra con `Actor.FindWithTag( "Player" )`.

### Capas

( `LayerLaser.cs`, en *Laser* ). El láser cruza su carril por un bloque fantasma violeta en *Ignore Raycast*, un cristal azul en *Glass* y un blanco rojo en *Targets*, hasta una pared en *Default*. *Laser hits* cambia la máscara de capas del rayo. El haz se detiene en el primer cuerpo cuya capa está en la máscara, y *Try it* lo nombra junto con su capa ( `LayerMask.LayerToName` ):

- **default** ( `LayerMask.DefaultRaycastLayers`, lo que usa una consulta sin máscara ): todas las capas menos Ignore Raycast, así que atraviesa el fantasma y se detiene en el cristal;
- **Targets only** ( `LayerMask.GetMask( "Targets" )` ): a través del cristal hasta el blanco;
- **Default only**: directo a la pared;
- **Glass and Targets** ( `GetMask( "Glass, Targets" )` ): otra vez el cristal;
- **Everything** ( `LayerMask.Everything` ): también el fantasma. Ponte en el haz: estás en Default, así que bloqueas todas las máscaras menos Targets only y Glass and Targets.

### AddComponent

( `ComponentWorkshop.cs`, en *Workshop console* ). La caja del estante tiene un colisionador de caja y ningún Rigidbody, así que es un cuerpo estático. Cerca de la consola:

- **E** la copia sobre la placa ( `Actor.Instantiate` ), etiqueta la copia como *Crate* y le da un Rigidbody ( `AddComponent<Rigidbody>()` ). Un Rigidbody nuevo empieza siendo cinemático, igual que el del menú Add Component, así que el script pone `IsKinematic = false` y la caja cae;
- **T** da a la caja más nueva un Light ( `AddComponent<Light>()`, y luego su color, intensidad y alcance ), o se lo quita ( `RemoveComponent<Light>()` );
- **X** quita el Rigidbody a todos los actores con la etiqueta Crate: se quedan congelados donde están, aún sólidos. El punto azul marca el lugar de caída. A partir de doce cajas desaparece la más antigua.
