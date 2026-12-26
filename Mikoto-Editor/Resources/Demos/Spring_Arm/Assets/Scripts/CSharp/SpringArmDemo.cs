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
/// The demo's camera controls on top of what ThirdPersonPlayer gives the arm: one swaps the shoulder, and holding AimButton
/// aims. While aiming, a marker sits at the arm's aim point
/// ( what the crosshair covers ) and a beam runs to it from the character's right hand, the way a
/// shot would travel.
/// </summary>
[RequireComponent(typeof(SpringArm))]
public sealed class SpringArmDemo : Behaviour
{
    // The beam starts this high above the character's feet and this far right of it, at the hand.
    private const float HandHeight = 1.3f;
    private const float HandSide = 0.25f;

    // The beam is the shared cube, this many metres from its centre to a face: a scale of
    // MetresToScale times a length spans that length.
    private const float CubeHalfSize = 1.0f;
    private const float MetresToScale = 0.5f / CubeHalfSize;

    // Points this close count as one: no beam is drawn between them.
    private const float MinBeamLength = 0.01f;

    [Header("Controls")]
    public MouseButton AimButton = MouseButton.Left;

    [Header("Scene")]
    public string MarkerName = "Aim marker";
    public string BeamName = "Aim beam";
    public string CrosshairName = "Crosshair";

    [Tooltip("The beam's thickness in metres.")]
    public float BeamWidth = 0.025f;

    [Tooltip("How far the aim reaches past the character, in metres.")]
    public float AimRange = 200.0f;

    private SpringArm _arm = null!;
    private Actor _marker = null!;
    private Actor _beam = null!;
    private Canvas? _crosshair;

    private void Awake()
    {
        Demo.AddControls(panel =>
        {
            panel.Choice("Shoulder", ["Left", "Right"], () => _arm.RightShoulder ? 1 : 0, _ => _arm.SwapShoulder());
            panel.Button("Swap shoulder", () => _arm.SwapShoulder(), Key.Q);
            panel.Readout("Arm", () => $"{_arm.ArmLength:0.0} m");
        });
        Demo.AddKey("Left mouse", "Aim");
    }

    private void Start()
    {
        _arm = GetComponent<SpringArm>()!;
        _marker = Actor.Find(MarkerName) ?? throw new InvalidOperationException($"{MarkerName} is missing.");
        _beam = Actor.Find(BeamName) ?? throw new InvalidOperationException($"{BeamName} is missing.");
        _crosshair = Actor.Find(CrosshairName)?.GetComponent<Canvas>();
        ShowAim(false);
    }

    private void Update()
    {
        bool aiming = Input.IsPointerOver && Input.GetMouseButton(AimButton);
        _arm.Aiming = aiming;
        ShowAim(aiming);

        // The camera moves after every late update, so this reads last frame's view: a frame
        // behind, which the eye doesn't catch.
        Transform? target = _arm.Target?.Transform;

        if (aiming && target is not null)
        {
            Vector3 aim = _arm.GetAimPoint(AimRange);
            Vector3 hand = target.Position + Vector3.Up * HandHeight + Transform.Right * HandSide;
            _marker.Transform!.Position = aim;
            PlaceBeam(hand, aim);
        }

        _crosshair?.SetText("Crosshair", aiming ? "+" : "");
    }

    // Stretches the beam cube from one point to the other along its Z axis.
    private void PlaceBeam(Vector3 from, Vector3 to)
    {
        Vector3 span = to - from;
        float length = span.Magnitude;
        Transform beam = _beam.Transform!;

        if (length < MinBeamLength)
        {
            beam.LocalScale = Vector3.Zero;
            return;
        }

        beam.Position = (from + to) * 0.5f;
        beam.Rotation = Quaternion.LookRotation(span / length);
        float width = BeamWidth * MetresToScale;
        beam.LocalScale = new Vector3(width, width, length * MetresToScale);
    }

    private void ShowAim(bool visible)
    {
        if (_marker.ActiveSelf != visible)
        {
            _marker.SetActive(visible);
            _beam.SetActive(visible);
        }
    }
}
