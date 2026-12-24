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
/// Shows what the water does next to the player ( <see cref="Water.Sample"/>: height, current and
/// foam ), and drops floats into it to see where they go.
/// </summary>
public sealed class RiverWalk : Behaviour
{
    public Key DropKey = Key.F;

    [Tooltip("The floats are called this and a number.")]
    public string FloatName = "Float";
    public int FloatCount = 8;

    [Tooltip("Metres in front of the player, and above the ground.")]
    public Vector2 DropOffset = new(2.5f, 1.8f);

    public string HudName = "River HUD";

    // The surface must be this near to count as "here", and the text changes this often.
    private const float Reach = 6f;
    private const float RefreshSeconds = 0.2f;

    private Canvas? _hud;
    private int _next;
    private float _sinceRefresh;

    private void Start()
    {
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        if (Input.GetKeyDown(DropKey))
        {
            Drop();
        }

        _sinceRefresh += Time.DeltaTime;

        if (_sinceRefresh >= RefreshSeconds)
        {
            _sinceRefresh = 0f;
            _hud?.SetText("Water", Describe());
        }
    }

    private string Describe()
    {
        Vector3 ahead = Transform.Position + Transform.Forward;

        if (!Water.Sample(ahead, out WaterSample water) || Mathf.Abs(water.Point.Y - ahead.Y) > Reach)
        {
            return "Water: walk up to it, or into it";
        }

        return $"Water: {water.Flow.Magnitude:0.0} m/s, foam {water.Foam * 100f:0} %, {Mathf.Max(water.Point.Y - Terrain.GetHeight(ahead), 0f):0.0} m deep";
    }

    private void Drop()
    {
        _next = _next % FloatCount + 1;
        Actor? dropped = Actor.Find($"{FloatName} {_next}");

        if (dropped?.GetComponent<Rigidbody>() is not { } body)
        {
            return;
        }

        dropped.Transform.Position = Transform.Position + Transform.Forward * DropOffset.X + Vector3.Up * DropOffset.Y;
        body.Velocity = Transform.Forward * 2f;
        body.WakeUp();
    }
}
