using Mikoto.Hosting;

namespace Mikoto;

/// <summary>
/// Run-time values of material parameter collections (.mpc files), shared by every material
/// that reads them. A value stays set until cleared or until play stops.
/// </summary>
public static class ParameterCollection
{
    /// <summary>Sets a scalar entry, or the first component of a vector entry.</summary>
    /// <param name="collection">Path of the .mpc file, as used in the material graph.</param>
    /// <param name="entry">Entry name in the collection.</param>
    public static void SetValue(string collection, string entry, float value)
    {
        Vector4 floats = default;
        floats.X = value;
        NativeBridge.SetCollectionValue(collection, entry, floats);
    }

    /// <summary>Sets a vector entry; a scalar entry takes X.</summary>
    public static void SetValue(string collection, string entry, Vector4 value)
    {
        NativeBridge.SetCollectionValue(collection, entry, value);
    }

    /// <summary>Drops every run-time value, so materials read the collection files again.</summary>
    public static void ClearValues()
    {
        NativeBridge.ClearCollectionValues();
    }
}
