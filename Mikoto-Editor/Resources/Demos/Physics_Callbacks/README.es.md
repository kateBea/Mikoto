# Avisos de la física

Lo que oye un script cuando las cosas se tocan: entrar, permanecer y salir, para cuerpos sólidos y para disparadores.

Pulsa Play y camina contra las cosas. *Try it* muestra el último evento; la consola los guarda todos.

## Estaciones

### Colisiones sólidas

`OnCollisionEnter`, `OnCollisionStay` y `OnCollisionExit` con el bloque, el escalón y la caja. La caja tiene un cuerpo móvil, así que puedes empujarla.

### Disparador verde

Una caja que no bloquea el paso. `OnTriggerEnter` cuando entras, `OnTriggerStay` en cada paso de física mientras estás dentro y `OnTriggerExit` cuando sales.

### Disparador ámbar

Lo mismo, para tener dos a la vez: empuja la caja a uno y quédate en el otro.

## Scripts

`CallbackLogger.cs` está en cada cuerpo y anota lo que oye. Su *Etiqueta* dice quién habla.
