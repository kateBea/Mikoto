namespace Mikoto;

/// <summary>Shape of a short-lived wind emitter. Values match scene::WindEmitterKind in Scene/Wind.hh.</summary>
public enum WindEmitterKind : uint
{
    /// <summary>Pushes outward from its centre: blasts, footsteps.</summary>
    Radial = 0,

    /// <summary>Swirls around its direction axis: dust devils, rotor wash.</summary>
    Vortex = 1,

    /// <summary>Blows along its direction inside its radius: a guiding wind.</summary>
    Directional = 2,
}
