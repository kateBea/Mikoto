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

/// <summary>An Animation_Playground exhibit that keeps posing while the player explores: Aim turns
/// the head after a moving target, Reach bends the right arm to touch one.</summary>
[RequireComponent(typeof(Animator))]
public sealed class AnimationPlaygroundExhibit : Behaviour
{
    public enum ExhibitMode
    {
        Aim = 1,
        Reach = 2,
    }

    public ExhibitMode Mode = ExhibitMode.Aim;

    private Animator _animator = null!;
    private Transform _target = null!;
    private int _joint;
    private int _middle;
    private int _end;
    private float _time;
    private Vector3 _origin;

    private void Awake()
    {
        _animator = GetComponent<Animator>()!;
        _origin = Transform.LocalPosition;
        string targetName = Mode == ExhibitMode.Aim ? "Aim target" : "Reach target";
        _target = Actor.Find(targetName)?.Transform ?? throw new InvalidOperationException($"{targetName} is missing.");
        _joint = _animator.FindJoint(Mode == ExhibitMode.Aim ? "mixamorig:Head_06" : "mixamorig:RightArm_035");
        _middle = _animator.FindJoint("mixamorig:RightForeArm_036");
        _end = _animator.FindJoint("mixamorig:RightHand_037");

        if (_joint < 0 || (Mode == ExhibitMode.Reach && (_middle < 0 || _end < 0)))
        {
            throw new InvalidOperationException("The exhibit's joint chain is missing.");
        }
    }

    private void Update()
    {
        _time += Time.DeltaTime;

        // The target sways in front of the model: at head height for Aim, at hand height for Reach.
        Vector3 target = _origin + (Mode == ExhibitMode.Aim
            ? new Vector3(MathF.Sin(_time * 0.8f) * 0.65f, 1.65f + MathF.Sin(_time * 0.5f) * 0.18f, 1.8f)
            : new Vector3(-0.45f + MathF.Sin(_time * 0.8f) * 0.12f, 1.05f + MathF.Cos(_time) * 0.17f, 0.35f));
        _target.LocalPosition = target;

        if (Mode == ExhibitMode.Aim)
        {
            _animator.SetAimIK(0, _joint, target, Vector3.Up, Vector3.Forward, Vector3.Up, 0.75f);
        }
        else
        {
            _animator.SetTwoBoneIK(0, _joint, _middle, _end, target, new Vector3(-1.0f, -0.35f, 0.0f), 0.9f);
        }
    }
}
