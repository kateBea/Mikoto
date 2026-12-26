# Physics Callbacks

What a script hears when things touch: enter, stay and exit, for solid bodies and for triggers.

Press Play and walk into things. *Try it* shows the last event; the Console keeps all of them.

## Stations

### Solid collisions

`OnCollisionEnter`, `OnCollisionStay` and `OnCollisionExit` with the block, the step and the crate. The crate has a moving body, so you can push it.

### Green trigger

A box that doesn't block. `OnTriggerEnter` when you step in, `OnTriggerStay` in every physics step inside, `OnTriggerExit` when you leave.

### Amber trigger

The same, to have two at once: push the crate into one and stand in the other.

## Scripts

`CallbackLogger.cs` sits on every body and writes down what it hears. Its *Label* says who speaks.
