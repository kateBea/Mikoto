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
/// "Tags". Every glowing orb carries the Pickup tag and every red block the Hazard tag
/// ( the Inspector's Tag, under the actor's name ). The radar finds them by tag each frame
/// ( Actor.FindActorsWithTag ): orbs within RadarRange get a line from the player, and walking
/// into one collects it. Hazards are solid; an overlap around the player finds what it touches
/// and CompareTag tells a hazard from the rest.
/// </summary>
public sealed class TagRadar : Behaviour
{
    // Lines start at the player's chest.
    private const float ChestHeight = 1.1f;

    [Header("Tags")]
    public string PickupTag = "Pickup";
    public string HazardTag = "Hazard";

    [Header("Radar")]
    [Tooltip("Orbs nearer than this, in metres, get a line from the player.")]
    public float RadarRange = 9f;

    [Tooltip("Walking this close to an orb, in metres, collects it.")]
    public float CollectRadius = 1.0f;

    [Tooltip("How far around the player, in metres, hazards are felt.")]
    public float HazardRadius = 0.7f;

    private static readonly Color RadarColor = new(0.35f, 1f, 0.6f);
    private static readonly Color HazardColor = new(1f, 0.2f, 0.15f);

    private Actor? _player;
    private int _total;
    private int _collected;
    private bool _touching;

    private void Awake() => Demo.AddControls(panel => panel.Readout("Tags", Describe), 1);

    private void Start()
    {
        _player = Actor.FindWithTag("Player");
        _total = Actor.FindActorsWithTag(PickupTag).Length;
    }

    private void Update()
    {
        if (_player is null)
        {
            return;
        }

        Vector3 feet = _player.Transform!.Position;
        Vector3 chest = feet + Vector3.Up * ChestHeight;

        foreach (var orb in Actor.FindActorsWithTag(PickupTag))
        {
            Vector3 position = orb.Transform!.Position;
            float distance = (position - chest).Magnitude;

            if (distance <= CollectRadius)
            {
                Actor.Destroy(orb);
                ++_collected;
            }
            else if (distance <= RadarRange)
            {
                Debug.DrawLine(chest, position, RadarColor);
            }
        }

        // Each hazard shows its reach; touching one is found by tag among what the overlap returns.
        foreach (var hazard in Actor.FindActorsWithTag(HazardTag))
        {
            Debug.DrawSphere(hazard.Transform!.Position, HazardRadius + 0.5f, HazardColor);
        }

        bool touching = false;

        foreach (var actor in Physics.OverlapSphere(chest, HazardRadius))
        {
            touching |= actor.CompareTag(HazardTag);
        }

        _touching = touching;
    }

    private string Describe()
    {
        string status = _collected == _total ? "every orb collected" : $"{_collected} of {_total} orbs";
        return _touching ? status + ", and ouch, a Hazard!" : status;
    }
}
