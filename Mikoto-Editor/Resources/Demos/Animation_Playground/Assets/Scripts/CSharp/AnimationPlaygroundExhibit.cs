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
/// Moves an exhibit's target in front of its character. The character follows by itself: the scene ties
/// a goal of its rig to the target ( Inspector, Animator, Goals ), LookAt for one and RightHand for the other.
/// </summary>
public sealed class AnimationPlaygroundExhibit : Behaviour
{
    public enum ExhibitMode
    {
        Aim = 1,
        Reach = 2,
    }

    public ExhibitMode Mode = ExhibitMode.Aim;

    private Transform _target = null!;
    private float _time;
    private Vector3 _origin;

    private void Awake()
    {
        _origin = Transform.LocalPosition;
        string targetName = Mode == ExhibitMode.Aim ? "Aim target" : "Reach target";
        _target = Actor.Find(targetName)?.Transform ?? throw new InvalidOperationException($"{targetName} is missing.");
    }

    private void Update()
    {
        _time += Time.DeltaTime;

        // The target sways in front of the model: at head height for Aim, at hand height for Reach.
        _target.LocalPosition = _origin + (Mode == ExhibitMode.Aim
            ? new Vector3(MathF.Sin(_time * 0.8f) * 0.65f, 1.65f + MathF.Sin(_time * 0.5f) * 0.18f, 1.8f)
            : new Vector3(-0.45f + MathF.Sin(_time * 0.8f) * 0.12f, 1.05f + MathF.Cos(_time) * 0.17f, 0.35f));
    }
}
