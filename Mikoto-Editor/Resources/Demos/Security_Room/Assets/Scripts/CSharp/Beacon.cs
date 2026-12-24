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
/// A warning lamp: it flashes and beeps at the same moment, so a recording shows whether its
/// picture and sound stay together.
/// </summary>
[RequireComponent(typeof(AudioSource))]
public sealed class Beacon : Behaviour
{
    [Tooltip("Seconds from one flash to the next.")]
    public float Period = 2f;

    [Tooltip("Seconds a flash lasts.")]
    public float Flash = 0.25f;

    private AudioSource? _sound;
    private Light? _lamp;
    private float _intensity;
    private float _time;

    private void Start()
    {
        _sound = GetComponent<AudioSource>();
        _lamp = GetComponent<Light>();
        _intensity = _lamp?.Intensity ?? 0f;
    }

    private void Update()
    {
        _time += Time.DeltaTime;

        if (_time >= Period)
        {
            _time -= Period;
            _sound?.Play();
        }

        if (_lamp is not null)
        {
            _lamp.Intensity = _time < Flash ? _intensity : 0f;
        }
    }
}
