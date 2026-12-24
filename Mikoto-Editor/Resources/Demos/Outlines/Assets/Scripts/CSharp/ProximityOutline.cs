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
/// Station 5. Outlines something the player can reach: the line fades in and widens as the player
/// comes closer, and is off beyond the range.
/// </summary>
public sealed class ProximityOutline : Behaviour
{
    public Actor? Player;

    [Tooltip("The outline starts to show at this distance, in metres.")]
    public float Range = 4.0f;

    [Tooltip("From this close it is full, in metres.")]
    public float FullDistance = 1.5f;

    public float FullWidth = 10.0f;

    private Outline _outline = null!;
    private Color _color;

    private void Start()
    {
        _outline = GetComponent<Outline>()!;
        _color = _outline.Color;
    }

    private void Update()
    {
        if (Player?.Transform is not { } player)
        {
            return;
        }

        float distance = (player.Position - Transform.Position).Magnitude;
        float closeness = Mathf.Clamp01((Range - distance) / (Range - FullDistance));

        // Switched off, an outline costs nothing.
        _outline.Enabled = closeness > 0.0f;
        _outline.Width = FullWidth * closeness;
        _outline.Color = new Color(_color.R, _color.G, _color.B, closeness);
    }
}
