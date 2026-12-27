# Prueba de carga del frame graph

Una ciudad por la que caminar ( unos 1 600 objetos ) detrás de muros que la tapan, con sombras, SSAO, partículas en GPU, vidrio en la cuadrícula de transparencia y texto, todo a la vez, para observar el frame graph y el descarte en la GPU. Activa la información del renderizador y date una vuelta.

## Estaciones

### Descarte por oclusión

Descarte Hi-Z en dos fases en la GPU: lo que se veía en el último fotograma se dibuja primero y crea una pirámide de profundidad; luego todo lo demás se compara con ella. El muro tapa casi toda la ciudad desde la fila de estaciones; lo que hay detrás no llega nunca al rasterizador.

Panel del renderizador > Culling: la cámara de depuración congela la vista de descarte para que puedas volar y ver qué se rechazó.

### Barreras y orden

Los pases se mueven al primer nivel que permiten sus recursos, así que los independientes quedan juntos. Las lecturas de un mismo recurso comparten una barrera ( grupos de lectura ) y los pases vecinos registran las suyas en una sola llamada ( grupos de barreras ).

Panel del renderizador > Frame graph: apaga Reorder passes, Merge read barriers y Group pass barriers de uno en uno y compara el número de barreras de la superposición.

### Cambios de tipo de trabajo

Cada cambio entre dibujar, despachar y copiar en la cola gráfica es un cambio de subcanal: la GPU se vacía antes de empezar el nuevo tipo de trabajo. Group workloads ordena cada nivel por tipo y mueve los pases sueltos a un nivel del suyo.

Superposición: Workload switches. Cambia Panel del renderizador > Frame graph > Group workloads y compara.

### Escrituras simultáneas

El vidrio y el humo de aquí suman ambos en una misma cuadrícula de extinción con sumas atómicas. Esos pases declaran escrituras simultáneas, así que van seguidos con una barrera antes del grupo en vez de una entre cada par.

Con Transparency > Method en Sorted esos pases desaparecen; compara los números de pases y barreras.

### Cómputo asíncrono

Los pases de cómputo que no comparten nada con el trabajo gráfico de alrededor pueden irse a la cola de cómputo en ventanas. La superposición los cuenta ( Async compute: pases en ventanas ).

Panel del renderizador > Frame graph > Async compute. Las partículas en GPU, la cuadrícula de transparencia y los pases de nubes y viento son los candidatos habituales.

## Controles

Pulsa Play y haz clic en Game. WASD camina respecto a la cámara, Shift corre, Espacio salta, el botón derecho gira la vista, la rueda acerca y R reinicia.
