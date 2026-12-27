# Laboratorio de partículas en GPU

El sistema de partículas: emisores como pilas de módulos ( nacimiento del emisor, actualización del emisor, nacimiento de partículas, actualización de partículas ), simulados por defecto en la GPU, con la CPU como alternativa.

## Estaciones

### GPU y CPU, una sola descripción

Dos fuentes idénticas. La izquierda se simula en la GPU y la derecha en la CPU ( Simulation mode en el inspector ). Deberían verse iguales: las pilas se compilan a la misma lista de módulos para ambas.

Mira las estadísticas: la fuente de CPU cuesta tiempo del hilo principal y una subida; la de GPU cuesta un despacho.

### Colisión con el búfer de profundidad

Unas bolas caen sobre escalones y una rampa y rebotan. El módulo de colisión compara cada partícula con el búfer de profundidad y su normal, así que cualquier superficie visible es un colisionador, sin formas de física. Respuestas: rebotar, parar o eliminar.

Las partículas que están detrás de algo o fuera de la vista no pueden ver la superficie: la atraviesan, a propósito.

### Curvas a lo largo de la vida

El tamaño y el color siguen curvas con claves durante la vida de cada partícula: la llama crece, luego encoge y pasa por blanco, amarillo, naranja, rojo y al final humo oscuro. Las claves son pares [ tiempo, valor ], que se editan en el editor de curvas del panel de partículas.

El humo de arriba no comparte con la llama más que el origen: un efecto contiene varios emisores.

### Ráfagas y cantidades

Una ráfaga en bucle de 4 000 partículas cada dos segundos, más un flujo constante de 2 000 por segundo. La ruta de GPU las crea, las envejece y las compacta en cómputo, y las dibuja con argumentos indirectos: la CPU nunca lee la cantidad.

Sube Capacity en el inspector para exigirle más; la superposición ( información del renderizador ) muestra los despachos.

### Partículas y vidrio

Las partículas con mezcla alfa se escriben junto con el vidrio en la cuadrícula de transparencia independiente del orden. Aquí sube vapor por detrás y a través de dos cristales tintados.

Cambia el panel del renderizador > Transparency > Method a Sorted: entonces los cristales ocultan el vapor como objetos enteros.

## Controles

Pulsa Play y haz clic en Game. WASD camina respecto a la cámara, Shift corre, Espacio salta, el botón derecho gira la vista, la rueda acerca y R reinicia. Las texturas de partículas son de Kenney ( CC0 ), en Shared/Particles.
