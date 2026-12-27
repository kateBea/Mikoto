# Niebla y luz

Una sala llena de calima para que se vea la propia luz: rayos de sol, focos y lámparas en la niebla.

Pulsa Play y camina con WASD. Mueve el sol con *Sun's height* y para los focos con **G**.

## Estaciones

### Rayos de sol

La calima es aire con algo dentro: el 4 % de la luz se dispersa cada dos metros. Cada ventana estrecha recorta una lámina de luz, y las columnas cortan en ella franjas oscuras. Los rayos brillan más cuando miras hacia el sol.

### Focos

Tres conos que suman blanco donde se cruzan, tanto en el aire como en el suelo. Tú los tapas: ponte en uno y busca tu sombra en la calima.

### Lámparas en la niebla

Una segunda niebla, mucho más densa, está pegada al suelo y se aclara hacia arriba. Las lámparas tienen un resplandor que no dibuja ningún efecto: es su luz en la niebla.

## Pruébalo en el editor

- *Hall haze* y *Ground fog* son actores con un componente **Niebla**: una caja, una bola o el mundo entero.
- Su **material de volumen** tiene la densidad. *Dispersión* es la parte de la luz que cada metro desvía, y *Anisotropía*, cuánta de ella sigue hacia delante. Por encima de 0, los rayos brillan más a contraluz.
- *Fog quality* fija lo fina que es la cuadrícula en la que se calcula la luz. Los rayos delgados necesitan una fina.
