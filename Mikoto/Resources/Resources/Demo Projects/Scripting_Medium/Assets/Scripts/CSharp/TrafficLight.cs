using System.Collections;
using Mikoto;

/// <summary>Station 3: a coroutine runs the lights in order, waiting between them
/// ( WaitForSeconds ), and holds while P is down ( WaitWhile ). No timers in Update.</summary>
public sealed class TrafficLight : Behaviour
{
    public float GreenSeconds = 2.0f;
    public float AmberSeconds = 1.0f;
    public float RedSeconds = 2.0f;

    private static readonly Color Off = new(0.02f, 0.02f, 0.02f);
    private Renderer? _red;
    private Renderer? _amber;
    private Renderer? _green;
    private Text? _label;

    private void Start()
    {
        _red = Transform.Find("Red")?.Actor?.GetComponent<Renderer>();
        _amber = Transform.Find("Amber")?.Actor?.GetComponent<Renderer>();
        _green = Transform.Find("Green")?.Actor?.GetComponent<Renderer>();
        _label = Transform.Find("Label")?.Actor?.GetComponent<Text>();
        StartCoroutine(Cycle());
    }

    private IEnumerator Cycle()
    {
        for (int cycle = 1; ; ++cycle)
        {
            Light(_green, "green", cycle, new Color(0.1f, 1.0f, 0.2f));
            yield return new WaitForSeconds(GreenSeconds);

            Light(_amber, "amber", cycle, new Color(1.0f, 0.6f, 0.05f));
            yield return new WaitForSeconds(AmberSeconds);

            Light(_red, "red", cycle, new Color(1.0f, 0.1f, 0.05f));
            yield return new WaitForSeconds(RedSeconds);

            // Holding P keeps the light red until it is let go.
            yield return new WaitWhile(() => Input.GetKey(Key.P));
        }
    }

    private void Light(Renderer? lamp, string name, int cycle, Color color)
    {
        foreach (Renderer? each in new[] { _red, _amber, _green })
        {
            if (each is not null)
            {
                each.EmissionColor = each == lamp ? color * 3.0f : Off;
            }
        }

        if (_label is not null)
        {
            _label.Value = $"C#\ncycle {cycle}: {name}";
        }
    }
}
