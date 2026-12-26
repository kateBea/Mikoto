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
/// The demo's camera operator. It cuts to a view: the camera takes the pose of the actor "View N / camera". And it changes what
/// auto exposure meters, luminance or perceived lightness.
/// </summary>
/// <remarks>
/// The camera itself meters luminance. A post-process volume that covers the whole scene overrides its
/// exposure settings with the same ones but for Perceived lightness, so the switch only turns the volume on and off.
/// </remarks>
public sealed class LightnessMeter : Behaviour, IDemoVisitor
{
    private const string VolumeName = "Perceived lightness metering";

    private static readonly string[] Views = ["Equal luminance", "Neon room", "The same room in white light"];

    private Actor? _volume;
    private int _view;
    private bool _perceived;

    public Vector3 Position => Transform.Position;

    public IReadOnlyList<DemoKey> Keys { get; } = [];

    /// <summary>Cuts to the view that is seen from there.</summary>
    public void Visit(Vector3 position, Vector3 target) =>
        Cut(Enumerable.Range(0, Views.Length).MinBy(index => ((Actor.Find($"View {index + 1} / camera")?.Transform.Position ?? Vector3.Zero) - position).Magnitude));

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Choice("View", Views, () => _view, Cut, Key.Alpha1);
        panel.Choice("Exposure meters", ["Luminance", "Perceived lightness"], () => _perceived ? 1 : 0, choice => Meter(choice == 1));
    });

    private void Start()
    {
        _volume = Actor.Find(VolumeName);
        Meter(false);
        Cut(0);
        DemoVisitor.Current = this;
    }

    private void OnDestroy() => DemoVisitor.Leave(this);

    private void Cut(int index)
    {
        _view = index;

        if (Actor.Find($"View {index + 1} / camera") is { Transform: { } pose })
        {
            Transform.Position = pose.Position;
            Transform.Rotation = pose.Rotation;
        }
    }

    private void Meter(bool perceived)
    {
        _perceived = perceived;
        _volume?.SetActive(perceived);
    }
}
