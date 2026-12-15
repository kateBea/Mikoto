using Mikoto;

/// <summary>Station 7: lights its cube from a ColorScheme asset, picked in the Inspector. Two lamps
/// run the same behaviour with different assets; changing an asset changes every lamp that uses it.</summary>
[RequireComponent(typeof(Renderer))]
public sealed class SchemeLamp : Behaviour
{
    public ColorScheme? Scheme;

    private Renderer _renderer = null!;

    private void Start() => _renderer = GetComponent<Renderer>()!;

    private void Update()
    {
        if (Scheme is null)
        {
            return;
        }

        float blend = 0.5f + 0.5f * MathF.Sin((float)Time.Elapsed * Scheme.PulseSpeed * 2.0f * Mathf.PI);
        Color color = Color.Lerp(Scheme.Primary, Scheme.Secondary, blend);
        _renderer.Color = color;
        _renderer.EmissionColor = color * 0.6f;
    }
}
