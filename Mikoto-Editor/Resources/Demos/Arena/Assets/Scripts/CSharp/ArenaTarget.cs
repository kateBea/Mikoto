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

/// <summary>A target on a rail. The server moves it and lays it down; where it is and how it lies reaches the others as movement.</summary>
public sealed class ArenaTarget : Behaviour
{
    private const float Lying = -86f;
    private const float TurnResponse = 12f;

    [Tooltip("Meters to each side.")]
    public float Travel = 3f;

    [Tooltip("For the way there and back.")]
    public float Seconds = 4f;

    public float DownSeconds = 2.5f;

    [Replicated(OnChanged = nameof(OnFallen))]
    [HideInInspector]
    public bool IsDown;

    private Vector3 _middle;
    private float _yaw;
    private float _time;
    private float _down;
    private float _angle;

    public void Fall()
    {
        IsDown = true;
        _down = DownSeconds;
    }

    private void Awake()
    {
        _middle = Transform.Position;
        _yaw = Transform.LocalEulerAngles.Y;
    }

    private void Update()
    {
        if (!Network.IsServer)
        {
            return;
        }

        if (IsDown)
        {
            _down -= Time.DeltaTime;
            IsDown = _down > 0f;
        }
        else
        {
            _time += Time.DeltaTime;
        }

        _angle += ((IsDown ? Lying : 0f) - _angle) * (1f - MathF.Exp(-TurnResponse * Time.DeltaTime));
        Transform.Position = _middle + new Vector3(MathF.Sin(_time * 2f * MathF.PI / Seconds) * Travel, 0f, 0f);
        Transform.LocalEulerAngles = new Vector3(_angle, _yaw, 0f);
    }

    private void OnFallen(bool before)
    {
        if (IsDown)
        {
            GetComponent<AudioSource>()!.Play();
        }
    }
}
