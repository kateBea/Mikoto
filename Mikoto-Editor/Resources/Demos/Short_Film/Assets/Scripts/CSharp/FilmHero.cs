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

/// <summary>Walks where the keys point, once the film has given its hero back.</summary>
[RequireComponent(typeof(CharacterController))]
public sealed class FilmHero : Behaviour, IDemoVisitor
{
    private const float MaxStep = 0.05f;
    private const float SpeedResponse = 10;
    private const float TurnResponse = 12;
    private const float Damping = 0.12f;

    public float WalkSpeed = 1.2f;
    public float RunSpeed = 3.5f;

    public Actor? Film;
    public Actor? Camera;

    private CharacterController _character = null!;
    private Animator _animator = null!;
    private SpringArm _arm = null!;
    private SequencePlayer? _film;
    private Vector3 _velocity;

    public Vector3 Position => Transform.Position;

    public IReadOnlyList<DemoKey> Keys { get; } = [new("WASD", "Walk"), new("Shift", "Run"), new("Right mouse", "Look around")];

    public void Visit(Vector3 position, Vector3 target)
    {
        Vector3 direction = target - position;
        Transform.LocalPosition = position;
        _velocity = Vector3.Zero;
        _arm.Yaw = MathF.Atan2(-direction.X, -direction.Z) * Mathf.Rad2Deg;
    }

    private void Awake()
    {
        _character = GetComponent<CharacterController>()!;
        _animator = Actor.GetComponentInChildren<Animator>() ?? throw new InvalidOperationException("The hero has no Animator.");
        _arm = Camera?.GetComponent<SpringArm>() ?? throw new InvalidOperationException("The camera has no Spring arm.");
        _film = Film?.GetComponent<SequencePlayer>();
        DemoVisitor.Current = this;
    }

    private void OnDestroy() => DemoVisitor.Leave(this);

    private void Update()
    {
        _animator.SetBool("Grounded", true);

        // While the film runs, the sequence moves him.
        if (_film is { IsPlaying: true })
        {
            _velocity = Vector3.Zero;
            _animator.SetFloat("Forward", 0);
            _character.Move(Vector3.Zero);
            return;
        }

        if (Input.GetMouseButton(MouseButton.Right))
        {
            _arm.Orbit(Input.MouseDelta);
        }

        _arm.Zoom(Input.MouseScrollDelta.Y);
        Walk(Mathf.Clamp(Time.DeltaTime, 0, MaxStep));
    }

    private void Walk(float dt)
    {
        float yaw = _arm.Yaw * Mathf.Deg2Rad;
        Vector3 ahead = new(-MathF.Sin(yaw), 0, -MathF.Cos(yaw));
        Vector3 aside = new(MathF.Cos(yaw), 0, -MathF.Sin(yaw));
        Vector3 wish = aside * DemoInput.Move.X + ahead * DemoInput.Move.Y;
        wish = wish.Magnitude > Mathf.Epsilon ? wish.Normalized : Vector3.Zero;
        float speed = Input.GetKey(Key.LeftShift) ? RunSpeed : WalkSpeed;
        _velocity += (wish * speed - _velocity) * (1 - MathF.Exp(-SpeedResponse * dt));

        if (wish != Vector3.Zero)
        {
            Vector3 angles = Transform.LocalEulerAngles;
            angles.Y += Mathf.DeltaAngle(angles.Y, MathF.Atan2(wish.X, wish.Z) * Mathf.Rad2Deg) * (1 - MathF.Exp(-TurnResponse * dt));
            Transform.LocalEulerAngles = angles;
        }

        _animator.SetFloat("Forward", _velocity.Magnitude, Damping);
        _animator.SetFloat("Side", 0);
        _character.Move(_velocity);
    }
}
