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
/// Station 1, debug drawing. A fan of rays turns around the post; each frame they are drawn with
/// no duration, so they last that frame only: green to what they hit, with a dot there, red to
/// their full length when they miss. Behind the player a breadcrumb is dropped with a duration,
/// so the trail fades out on its own.
/// </summary>
public sealed class DebugScanner : Behaviour
{
    // The fan sweeps from the post's head, above the post itself.
    private const float HeadHeight = 1.2f;
    private const float HeadSize = 0.4f;
    private const float HitDotRadius = 0.08f;
    private const float FullTurn = 360f;

    [Header("Fan")]
    [Tooltip("Rays around the post.")]
    public int RayCount = 24;

    [Tooltip("How far each ray reaches, in metres.")]
    public float Range = 8f;

    [Tooltip("Degrees per second the fan turns.")]
    public float TurnSpeed = 30f;

    [Header("Breadcrumbs")]
    [Tooltip("Seconds between breadcrumbs behind the player.")]
    public float BreadcrumbInterval = 0.4f;

    [Tooltip("Seconds a breadcrumb stays: Debug.DrawSphere's duration.")]
    public float BreadcrumbLifetime = 4f;

    public float BreadcrumbRadius = 0.12f;

    [Header("Scene")]
    public string HudName = "Toolkit HUD";

    private static readonly Color HitColor = new(0.2f, 1f, 0.35f);
    private static readonly Color MissColor = new(1f, 0.25f, 0.2f);
    private static readonly Color HeadColor = new(0.3f, 0.85f, 1f);
    private static readonly Color BreadcrumbColor = new(1f, 0.85f, 0.4f);

    private Actor? _player;
    private Canvas? _hud;
    private float _angle;
    private double _nextBreadcrumb;

    private void Start()
    {
        _player = Actor.FindWithTag("Player");
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
    }

    private void Update()
    {
        _angle = (_angle + TurnSpeed * Time.DeltaTime) % FullTurn;
        Vector3 origin = Transform.Position + Vector3.Up * HeadHeight;
        int hits = 0;

        for (int ray = 0; ray < RayCount; ++ray)
        {
            float radians = (_angle + FullTurn * ray / RayCount) * Mathf.Deg2Rad;
            var direction = new Vector3(Mathf.Sin(radians), 0f, Mathf.Cos(radians));

            if (Physics.Raycast(origin, direction, out var hit, Range))
            {
                Debug.DrawLine(origin, hit.Point, HitColor);
                Debug.DrawSphere(hit.Point, HitDotRadius, HitColor);
                ++hits;
            }
            else
            {
                Debug.DrawRay(origin, direction * Range, MissColor);
            }
        }

        Debug.DrawBox(origin, new Vector3(HeadSize, HeadSize, HeadSize), Quaternion.Euler(0f, _angle, 0f), HeadColor);

        if (_player is not null && Time.Elapsed >= _nextBreadcrumb)
        {
            Debug.DrawSphere(_player.Transform!.Position + Vector3.Up * BreadcrumbRadius, BreadcrumbRadius, BreadcrumbColor, BreadcrumbLifetime);
            _nextBreadcrumb = Time.Elapsed + BreadcrumbInterval;
        }

        _hud?.SetText("Scanner", $"1  Scanner: {hits} of {RayCount} rays hit something");
    }
}
