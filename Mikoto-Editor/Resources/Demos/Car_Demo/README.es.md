# Demo del coche

Un coche que puedes conducir y un patio que pone a prueba su suspensión: baches, un puente colgado de articulaciones, saltos y un eslalon.

Pulsa Play y conduce con WASD. Espacio frena, Shift tira del freno de mano y el botón derecho del ratón gira la cámara.

## Estaciones

### Baches

Cinco barras bajas que cruzan la carretera. Cada rueda tiene su propio muelle y amortiguador, así que la carrocería se mueve menos que las ruedas.

### Puente colgante

Veinte tablones sujetos por articulaciones entre dos rampas. Se hunden bajo el peso del coche y se balancean después.

### Rampas de salto

Tres rampas de 10, 15 y 20 grados. En el aire nada impulsa el coche; al caer, los muelles absorben la velocidad.

### Eslalon

Postes entre los que zigzaguear, y al lado baches que golpean un lado del coche cada vez.

## Cómo funciona

El coche es un cuerpo rígido con un componente **Vehículo**, y cada rueda es un actor con una **Rueda del vehículo**. Selecciónalos mientras conduces para cambiar la suspensión, el motor y el agarre. `CarDemo.cs` solo transmite lo que quiere el conductor, con `Vehicle.SetInputs`, y mueve la cámara.
