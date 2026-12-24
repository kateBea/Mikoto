using Mikoto;

/// <summary>Station 7: data in a file of its own ( Unity's ScriptableObject ). Create one from the
/// Content Browser ( Create > Scriptable asset > Color scheme ( C# ) ); the Warm and Cool files here
/// are two of them.</summary>
[CreateAssetMenu(MenuName = "Color scheme ( C# )", FileName = "Color scheme")]
public sealed class ColorScheme : ScriptableAsset
{
    public Color Primary = new(1.0f, 0.55f, 0.2f);
    public Color Secondary = new(1.0f, 0.85f, 0.4f);

    [Tooltip("Pulses per second.")]
    public float PulseSpeed = 1.5f;
}
