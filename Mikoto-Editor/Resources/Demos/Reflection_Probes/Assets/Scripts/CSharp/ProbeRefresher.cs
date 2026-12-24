using Mikoto;

/// <summary>Moves a block between two spots every few seconds and asks the reflection probe to
/// capture again after each move. The probe's refresh mode is Via scripting, so between moves its
/// reflection holds still: a capture costs only when the scene changes.</summary>
public sealed class ProbeRefresher : Behaviour
{
    [Tooltip("The actor with the reflection probe to refresh.")]
    public string ProbeName = "Scripted probe";

    public Vector3 Offset = new(0.0f, 0.0f, 3.0f);

    [Tooltip("Seconds between moves.")]
    public float Interval = 3.0f;

    private ReflectionProbe? _probe;
    private Vector3 _start;
    private float _time;
    private bool _moved;

    private void Start()
    {
        _start = Transform.Position;
        _probe = Actor.Find(ProbeName)?.GetComponent<ReflectionProbe>();
    }

    private void Update()
    {
        _time += Time.DeltaTime;

        if (_time < Interval)
        {
            return;
        }

        _time = 0.0f;
        _moved = !_moved;
        Transform.Position = _moved ? _start + Offset : _start;
        _probe?.RenderProbe();
    }
}
