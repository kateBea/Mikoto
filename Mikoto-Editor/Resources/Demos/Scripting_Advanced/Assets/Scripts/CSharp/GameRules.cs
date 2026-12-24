using Mikoto;

/// <summary>The gem game's rules, in a file of their own ( Assets/Data/CSharp ): Easy and Hard
/// are two of them. GemGame names one.</summary>
[CreateAssetMenu(MenuName = "Gem game rules ( C# )", FileName = "Gem game rules")]
public sealed class GameRules : ScriptableAsset
{
    [Tooltip("Seconds to collect every gem.")]
    public float TimeLimit = 60.0f;

    [Range(1, 9)]
    public int Lives = 3;

    [Tooltip("Seconds a hit protects the player from the next one.")]
    public float Shield = 1.0f;
}
