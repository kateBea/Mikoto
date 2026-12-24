using System.Collections;
using Mikoto;

/// <summary>
/// Station 1: writes each lifecycle message on its Text as it runs ( Unity's order: Awake, OnEnable,
/// Start, then FixedUpdate, Update and LateUpdate every frame ). Z disables the behaviour for two
/// seconds, so OnDisable and OnEnable show too.
/// </summary>
[RequireComponent(typeof(Text))]
public sealed class LifecycleLog : Behaviour
{
    private const float DisabledSeconds = 2.0f;

    private Text _text = null!;
    private readonly List<string> _events = [];
    private int _updates;
    private int _fixedUpdates;
    private int _lateUpdates;

    private void Awake()
    {
        _text = GetComponent<Text>()!;
        Add("Awake");
    }

    private void OnEnable() => Add("OnEnable");

    private void Start() => Add("Start");

    private void FixedUpdate() => ++_fixedUpdates;

    private void Update()
    {
        ++_updates;

        // A coroutine keeps running while its behaviour is disabled, so it can enable it again.
        if (Input.GetKeyDown(Key.Z))
        {
            StartCoroutine(PauseForAWhile());
        }
    }

    private void LateUpdate()
    {
        ++_lateUpdates;
        Show();
    }

    private void OnDisable()
    {
        Add("OnDisable");
        Show();
    }

    private IEnumerator PauseForAWhile()
    {
        Enabled = false;
        yield return new WaitForSeconds(DisabledSeconds);
        Enabled = true;
    }

    private void Add(string message)
    {
        _events.Add($"{message}  ( frame {Time.FrameCount} )");
    }

    private void Show()
    {
        _text.Value = "C#\n" + string.Join("\n", _events) +
            $"\nFixedUpdate x{_fixedUpdates}\nUpdate x{_updates}\nLateUpdate x{_lateUpdates}";
    }
}
