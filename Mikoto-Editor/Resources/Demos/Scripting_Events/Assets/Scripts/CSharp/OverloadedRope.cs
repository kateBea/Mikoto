//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

using Mikoto;

/// <summary>
/// Station 4. A weight on a rope that holds BreakForce newtons. Each click adds mass, until the
/// rope needs more than it can take; after a while a new rope holds it again.
/// </summary>
public sealed class OverloadedRope : Behaviour
{
    [Tooltip("Kilograms added per click.")]
    public float MassPerClick = 15.0f;

    [Tooltip("Seconds until the weight hangs again.")]
    public float RepairSeconds = 4.0f;

    public Actor? Rope;
    public Actor? Label;

    private const float Gravity = 9.81f;

    private Rigidbody _body = null!;
    private DistanceJoint _joint = null!;
    private Vector3 _start;
    private float _startMass;

    private void Start()
    {
        _body = GetComponent<Rigidbody>()!;
        _joint = GetComponent<DistanceJoint>()!;
        _start = Transform.Position;
        _startMass = _body.Mass;
    }

    private void OnMouseDown()
    {
        if (_joint.Enabled)
        {
            _body.Mass += MassPerClick;
            _body.WakeUp();
        }
    }

    private void OnJointBreak(float breakForce)
    {
        EventLog.Write($"{Actor.Name}: OnJointBreak( {breakForce:0} N )");
        StartCoroutine(Repair());
    }

    private System.Collections.IEnumerator Repair()
    {
        yield return new WaitForSeconds(RepairSeconds);

        _body.Mass = _startMass;
        _body.Velocity = Vector3.Zero;
        _body.AngularVelocity = Vector3.Zero;
        Transform.Position = _start;
        Transform.Rotation = Quaternion.Identity;
        _joint.Enabled = true;
    }

    private void Update()
    {
        Rope?.SetActive(_joint.Enabled);

        if (Label?.GetComponent<Text>() is { } label)
        {
            label.Value = $"{_body.Mass:0} kg pulls {_body.Mass * Gravity:0} N\nthe rope holds {_joint.BreakForce:0} N";
        }
    }
}
