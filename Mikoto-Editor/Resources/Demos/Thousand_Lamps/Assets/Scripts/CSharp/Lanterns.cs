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

/// <summary>Fifty lanterns: they light up and swing together with the other groups.</summary>
public sealed class Lanterns : Behaviour
{
    private const int GroupSize = 50;
    private const int GroupCount = 20;
    private const float SwingLength = 0.12f;
    private const float SwingSeconds = 2.6f;

    [Tooltip("Which fifty, from 0.")]
    public int Group;

    private static int s_count = GroupSize * GroupCount;
    private static bool s_swings;

    private readonly List<(Transform Lantern, Vector3 Place)> _lanterns = [];
    private bool _isLit = true;

    private void Awake()
    {
        if (Group == 0)
        {
            s_count = GroupSize * GroupCount;
            s_swings = false;
            Demo.AddControls(Build);
        }

        for (int index = 0; index < Transform.ChildCount; ++index)
        {
            Transform lantern = Transform.GetChild(index)!;
            _lanterns.Add((lantern, lantern.LocalPosition));
        }
    }

    private static void Build(DemoPanel panel)
    {
        panel.Slider("Lanterns", GroupSize, GroupSize * GroupCount, "", () => s_count, count => s_count = (int)count, GroupSize);
        panel.Switch("They swing", () => s_swings, swings => s_swings = swings, Key.G);

        if (GameSettings.IsRayTracingSupported)
        {
            panel.Choice("Their shadows", ["Shadow maps", "One sampled ray", "A ray for each"], () => !GameSettings.RayTracedShadows ? 0 : Rendering.SampledLamps ? 1 : 2, kind =>
            {
                GameSettings.RayTracedShadows = kind != 0;
                Rendering.SampledLamps = kind != 2;
            });
        }
    }

    private void Update()
    {
        bool isLit = Group * GroupSize < s_count;

        if (isLit != _isLit)
        {
            _isLit = isLit;

            foreach ((Transform lantern, _) in _lanterns)
            {
                lantern.Actor.SetActive(isLit);
            }
        }

        if (!_isLit || !s_swings)
        {
            return;
        }

        float time = (float)Time.Elapsed * MathF.Tau / SwingSeconds;

        foreach ((Transform lantern, Vector3 rest) in _lanterns)
        {
            // The wind reaches one after the other.
            float angle = time - rest.X * 0.35f - rest.Z * 0.2f;
            lantern.LocalPosition = rest + new Vector3(MathF.Sin(angle), MathF.Abs(MathF.Cos(angle)) * -0.15f, MathF.Cos(angle * 0.7f)) * SwingLength;
        }
    }
}
