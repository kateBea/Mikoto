using Mikoto;

/// <summary>Draws the rope of a DistanceJoint held to the world: a sprite one metre tall,
/// stretched from the joint's anchor in the world to the one on its body.</summary>
[RequireComponent(typeof(SpriteRenderer))]
public sealed class Rope2D : Behaviour
{
    [Tooltip("The actor with the DistanceJoint.")]
    public Actor? Load;

    private DistanceJoint? _joint;

    private void Start() => _joint = Load?.GetComponent<DistanceJoint>();

    private void LateUpdate()
    {
        if (_joint is null || Load?.Transform is not Transform load)
        {
            return;
        }

        Vector3 from = _joint.AnchorB;
        Vector3 to = load.TransformPoint(_joint.AnchorA);
        Vector3 rope = from - to;
        float length = MathF.Sqrt(rope.X * rope.X + rope.Y * rope.Y);

        // The sprite stands along Y: turn Y onto the rope.
        float degrees = MathF.Atan2(-rope.X, rope.Y) * 180.0f / MathF.PI;
        Transform.Position = new Vector3((from.X + to.X) * 0.5f, (from.Y + to.Y) * 0.5f, Transform.Position.Z);
        Transform.Rotation = Quaternion.AngleAxis(degrees, new Vector3(0.0f, 0.0f, 1.0f));
        Transform.LocalScale = new Vector3(1.0f, length, 1.0f);
    }
}
