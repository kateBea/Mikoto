using Mikoto;

/// <summary>Station 4: G counts down with an async method ( Unity's Awaitable ): each await
/// resumes on the engine thread a second later, with no coroutine and no timer. Pressing G again
/// abandons the running countdown and starts a new one. After "Go!" it waits for H.</summary>
public sealed class Countdown : Behaviour
{
    public int From = 3;
    public string ReadoutName = "Countdown readout / C#";

    private Text? _readout;
    private int _run;

    private void Start()
    {
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
        Show("C#: press G");
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.G))
        {
            Run();
        }
    }

    // async void starts the method and returns at its first await, as a fire-and-forget task.
    private async void Run()
    {
        int run = ++_run;

        for (int count = From; count > 0; --count)
        {
            Show($"C#: {count}");
            await Awaitable.WaitForSecondsAsync(1.0f);

            // A newer press started another countdown: this one stops here.
            if (run != _run || !Enabled)
            {
                return;
            }
        }

        Show("C#: Go!\nhold H");

        while (!Input.GetKey(Key.H))
        {
            await Awaitable.NextFrameAsync();

            if (run != _run)
            {
                return;
            }
        }

        Show("C#: done\n( await )");
    }

    private void Show(string text)
    {
        if (_readout is not null)
        {
            _readout.Value = text;
        }
    }
}
