using Mikoto;

/// <summary>Station 2: the head turns to face the target ( Transform.LookAt ), and its child moon
/// turns with it. The readout shows the moon in its parent's space ( LocalPosition, fixed ) and in
/// the world ( Position, moving ), and TransformPoint turning one into the other.</summary>
public sealed class Watcher : Behaviour
{
    [Tooltip("What the head looks at: drag the player here.")]
    public Actor? Target;

    public string ReadoutName = "Watcher readout / C#";

    private Transform? _moon;
    private Text? _readout;

    private void Start()
    {
        _moon = Transform.Find("Moon");
        _readout = Actor.Find(ReadoutName)?.GetComponent<Text>();
    }

    private void LateUpdate()
    {
        if (Target?.Transform is { } target)
        {
            Transform.LookAt(target.Position);
        }

        if (_moon is null || _readout is null)
        {
            return;
        }

        Vector3 local = _moon.LocalPosition;
        Vector3 world = _moon.Position;
        Vector3 viaParent = Transform.TransformPoint(local);
        _readout.Value = $"C# moon\nlocal  {local.X:0.0} {local.Y:0.0} {local.Z:0.0}\nworld  {world.X:0.0} {world.Y:0.0} {world.Z:0.0}\n" +
                         $"TransformPoint {viaParent.X:0.0} {viaParent.Y:0.0} {viaParent.Z:0.0}";
    }
}
