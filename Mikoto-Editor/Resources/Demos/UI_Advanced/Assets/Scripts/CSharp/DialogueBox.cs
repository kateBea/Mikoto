using System.Linq;
using System.Text;
using Mikoto;

/// <summary>The guide's dialogue: the line types out letter by letter ( SetText each frame ), and
/// the choices are buttons written into the page as markup ( SetRml ), one per answer.</summary>
public sealed class DialogueBox : Behaviour
{
    // Letters typed per second.
    private const float TypingSpeed = 45.0f;

    private sealed record Node(string Line, (string Answer, int Next)[] Choices);

    // The conversation: each choice leads to a node, -1 ends it.
    private static readonly Node[] Nodes =
    {
        new("Welcome to the crystal fields! Everything you see on screen is an HTML-like document styled with CSS.",
            new[] { ("What should I do?", 1), ("How is this made?", 2), ("Bye.", -1) }),
        new("Pick up the eight crystals, sell them at the shop over there, and buy the crown. Mind the red pads.",
            new[] { ("How is this made?", 2), ("Got it.", -1) }),
        new("Each screen is a UI Document component with an .rml file. Scripts set its data model and poll its buttons. The shop is a panel in the world.",
            new[] { ("What should I do?", 1), ("Neat. Bye!", -1) }),
    };

    private UiDocument? _ui;
    private int _node;
    private float _typed;
    private bool _open;

    private void Start() => _ui = Actor.GetComponent<UiDocument>();

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        var talking = GameState.Mode == GameMode.Dialogue;

        if (talking && !_open)
        {
            Open(0);
        }

        _open = talking;
        _ui.Visible = talking;

        if (!talking)
        {
            return;
        }

        var line = Nodes[_node].Line;
        _typed = Mathf.Min(_typed + TypingSpeed * Time.UnscaledDeltaTime, line.Length);
        _ui.SetText("line", line[..(int)_typed]);

        // Any key or click finishes the line at once.
        if (_typed < line.Length && (Input.GetKeyDown(Key.Space) || Input.GetMouseButtonDown(MouseButton.Left)))
        {
            _typed = line.Length;
        }

        var choices = Nodes[_node].Choices;

        for (var index = 0; index < choices.Length; ++index)
        {
            if (_ui.WasClicked($"choice{index}"))
            {
                Open(choices[index].Next);
                return;
            }
        }
    }

    private void Open(int node)
    {
        if (node < 0)
        {
            GameState.SetMode(GameMode.Playing);
            return;
        }

        _node = node;
        _typed = 0.0f;

        var buttons = new StringBuilder();

        foreach (var (choice, index) in Nodes[node].Choices.Select((choice, index) => (choice, index)))
        {
            buttons.Append($"<button id=\"choice{index}\">{UiElement.Escape(choice.Answer)}</button>");
        }

        _ui!.SetRml("choices", buttons.ToString());
        _ui.Focus("choice0");
    }
}
