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
/// Shells that dig real craters: where one lands, <see cref="Terrain.Sculpt"/> takes the ground
/// away and <see cref="Terrain.Paint"/> burns it. Throws one, raises mounds, and can drop
/// shells on a field by itself.
/// </summary>
public sealed class ShellThrower : Behaviour
{
    [Header("Shell")]
    public string ShellName = "Shell";
    public string BurstName = "Shell burst";
    public string CameraName = "Orbit camera";
    [Tooltip("Metres per second.")]
    public float ThrowSpeed = 17f;
    public float HandHeight = 1.5f;

    [Header("Crater")]
    public float Radius = 2.6f;
    [Tooltip("Metres at the middle.")]
    public float Depth = 0.9f;
    [Tooltip("The burnt ring reaches this much further than the pit.")]
    public float ScorchScale = 1.5f;
    public string ScorchLayer = "Burnt";

    [Header("Mound")]
    public float MoundDistance = 5f;
    public float MoundRadius = 4f;
    public float MoundHeight = 0.8f;

    [Header("The field shells drop on by themselves")]
    public Vector3 Field = new(0f, 0f, -92f);
    public float FieldRadius = 20f;
    [Tooltip("Seconds between two; none once FieldShells have landed.")]
    public float Interval = 3.5f;
    public int FieldShells = 40;
    public float DropHeight = 45f;

    private const float Gravity = 9.81f;
    private const float LongestFlight = 12f;

    private sealed class Shell(Actor actor)
    {
        public Actor Actor { get; } = actor;
        public Vector3 Velocity;
        public float Flight;
        public bool IsFlying;
    }

    private readonly List<Shell> _shells = [];
    private readonly Random _random = new(39);
    private Actor? _template;
    private Actor? _burst;
    private Actor? _camera;
    private float _untilNext;
    private int _dropped;

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Button("Throw a shell", Throw, Key.T);
        panel.Button("Raise a mound", Raise, Key.G);
        panel.Slider("Crater", 1, 6, "m", () => Radius, radius => Radius = radius, 0.1f);
    });

    private void Start()
    {
        _template = Actor.Find(ShellName);
        _burst = Actor.Find(BurstName);
        _camera = Actor.Find(CameraName);
        _template?.SetActive(false);
        _untilNext = Interval;
    }

    private void Update()
    {
        DropOnField();

        foreach (Shell shell in _shells)
        {
            if (shell.IsFlying)
            {
                Fly(shell);
            }
        }
    }

    private void Raise()
    {
        // A negative depth raises the ground; whoever stands on it goes up with it.
        Vector3 place = Transform.Position + GetForward() * MoundDistance;
        Terrain.Sculpt(place, MoundRadius, -MoundHeight, "");
    }

    private Vector3 GetForward()
    {
        Vector3 forward = _camera?.Transform?.Forward ?? Transform.Forward;
        forward.Y = 0f;
        return forward.Normalized;
    }

    private void Throw()
    {
        Vector3 direction = (GetForward() + Vector3.Up * 0.45f).Normalized;
        Launch(Transform.Position + Vector3.Up * HandHeight, direction * ThrowSpeed);
    }

    private void DropOnField()
    {
        _untilNext -= Time.DeltaTime;

        if (_untilNext > 0f || _dropped >= FieldShells)
        {
            return;
        }

        _untilNext = Interval;
        ++_dropped;

        // The square root spreads them evenly over the circle.
        float distance = Mathf.Sqrt((float)_random.NextDouble()) * FieldRadius;
        float angle = (float)_random.NextDouble() * 360f * Mathf.Deg2Rad;
        Vector3 place = Field + new Vector3(Mathf.Cos(angle) * distance, 0f, Mathf.Sin(angle) * distance);
        place.Y = Terrain.GetHeight(place) + DropHeight;
        Launch(place, Vector3.Zero);
    }

    private void Launch(Vector3 position, Vector3 velocity)
    {
        Shell? shell = _shells.Find(candidate => !candidate.IsFlying);

        if (shell is null)
        {
            if (_template is null || Actor.Instantiate(_template, position, Quaternion.Identity) is not { } actor)
            {
                return;
            }

            shell = new Shell(actor);
            _shells.Add(shell);
        }

        shell.Actor.Transform!.Position = position;
        shell.Velocity = velocity;
        shell.Flight = 0f;
        shell.IsFlying = true;
        shell.Actor.SetActive(true);
    }

    private void Fly(Shell shell)
    {
        Transform transform = shell.Actor.Transform!;
        shell.Velocity += Vector3.Down * (Gravity * Time.DeltaTime);
        shell.Flight += Time.DeltaTime;

        Vector3 position = transform.Position + shell.Velocity * Time.DeltaTime;
        bool landed = Terrain.IsAt(position) && position.Y <= Terrain.GetHeight(position);

        if (landed)
        {
            position.Y = Terrain.GetHeight(position);
            Burst(position);
        }

        if (landed || shell.Flight > LongestFlight)
        {
            shell.IsFlying = false;
            shell.Actor.SetActive(false);
            return;
        }

        transform.Position = position;
    }

    private void Burst(Vector3 position)
    {
        Terrain.Sculpt(position, Radius, Depth, "");
        Terrain.Paint(position, Radius * ScorchScale, ScorchLayer, 1f);

        if (_burst is null)
        {
            return;
        }

        _burst.Transform!.Position = position;
        _burst.GetComponent<ParticleSystem>()?.Restart();
        _burst.GetComponent<AudioSource>()?.Play();
    }
}
