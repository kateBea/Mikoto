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
/// Footsteps that sound like the ground: every step asks the terrain which material layer is under
/// the foot ( <see cref="Terrain.GetLayer"/> ) and plays that layer's clip.
/// </summary>
public sealed class GroundSteps : Behaviour
{
    [Tooltip("Metres between two steps.")]
    public float StepLength = 0.85f;

    [Tooltip("Relative to the project; the layer's name is the file's.")]
    public string ClipFolder = "Assets/Audio/Steps";

    [Tooltip("Heard on anything that isn't terrain.")]
    public string OtherGround = "Stone";

    [Tooltip("Pitch differs this much from step to step, so they don't sound the same.")]
    [Range(0f, 0.5f)]
    public float PitchScatter = 0.12f;

    public string HudName = "Workshop HUD";

    private const float FootHeight = 1.4f;
    private const float LongestStep = 2f;

    private readonly Random _random = new(39);
    private AudioSource? _audio;
    private Canvas? _hud;
    private Vector3 _last;
    private float _walked;
    private string _ground = "";

    private void Start()
    {
        _audio = GetComponent<AudioSource>();
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        _last = Transform.Position;
    }

    private void Update()
    {
        Vector3 position = Transform.Position;
        Vector3 moved = position - _last;
        _last = position;
        moved.Y = 0f;

        ShowGround(GetGround(position));

        // A jump or a reset isn't a walk.
        if (moved.Magnitude > LongestStep)
        {
            return;
        }

        _walked += moved.Magnitude;

        if (_walked >= StepLength)
        {
            _walked = 0f;
            Step();
        }
    }

    /// <summary>The layer under the feet, or <see cref="OtherGround"/> on a floor, a step or in the air.</summary>
    private string GetGround(Vector3 position)
    {
        bool stands = Terrain.IsAt(position) && Mathf.Abs(position.Y - Terrain.GetHeight(position)) < FootHeight;
        return stands ? Terrain.GetLayer(position) : OtherGround;
    }

    private void Step()
    {
        if (_audio is null || _ground.Length == 0)
        {
            return;
        }

        _audio.Pitch = 1f + ((float)_random.NextDouble() * 2f - 1f) * PitchScatter;
        _audio.PlayClip($"{ClipFolder}/{_ground}.wav");
    }

    private void ShowGround(string ground)
    {
        if (ground == _ground)
        {
            return;
        }

        _ground = ground;
        _hud?.SetText("Ground", $"Ground: {_ground}");
    }
}
