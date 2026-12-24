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

/// <summary>A bolt from the crossbow. It flies to where the shot's ray ended and strikes what is there.</summary>
public sealed class LabBolt : Behaviour
{
    public float Speed = 45f;

    [Tooltip("Seconds it sticks in a wall.")]
    public float Sticks = 4f;

    private static readonly Vector3 Away = new(0f, -20f, 0f);

    private LabKnight? _target;
    private Vector3 _from;
    private Vector3 _to;
    private Vector3 _impulse;
    private float _way;
    private float _rest;
    private bool _flies;

    public void Fly(Vector3 from, Vector3 to, LabKnight? target, Vector3 impulse)
    {
        _from = from;
        _to = to;
        _target = target;
        _impulse = impulse;
        _way = 0f;
        _rest = 0f;
        _flies = true;
        Transform.Position = from;
        Transform.Rotation = Quaternion.LookRotation((to - from).Normalized);
    }

    private void Update()
    {
        if (_flies)
        {
            float length = (_to - _from).Magnitude;
            _way = Mathf.Min(_way + Speed * Time.DeltaTime, length);
            Transform.Position = _from + (_to - _from).Normalized * _way;

            if (_way >= length)
            {
                _flies = false;
                _rest = _target is null ? Sticks : 0f;
                _target?.Hit(_to, _impulse);
            }
        }
        else if (_rest > 0f)
        {
            _rest -= Time.DeltaTime;
        }
        else
        {
            Transform.Position = Away;
        }
    }
}
