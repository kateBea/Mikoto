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
/// A flight through the demo before it begins: the sequence of this actor's Sequence Player, which the Sequencer panel edits.
/// It plays by itself once, as the guide opens once, and again from the menu. Any key ends it.
/// </summary>
public sealed class OpeningFlight : Behaviour
{
    private static readonly Key[] EndKeys = [Key.Escape, Key.Space, Key.Return, Key.W, Key.A, Key.S, Key.D, Key.H, Key.E, Key.F1];
    private static readonly GamepadButton[] EndButtons = [GamepadButton.South, GamepadButton.East, GamepadButton.Start, GamepadButton.Back];

    private SequencePlayer? _player;

    /// <summary>The scene's flight; null where it has none.</summary>
    public static OpeningFlight? Current { get; private set; }

    public bool IsFlying => _player is { IsPlaying: true };

    public void Fly() => _player?.Play();

    private void Awake() => Current = this;

    private void Start()
    {
        _player = GetComponent<SequencePlayer>();

        if (!DemoFiles.WasFlightSeen())
        {
            DemoFiles.RememberFlight();
            Fly();
        }
    }

    private void OnDestroy()
    {
        if (ReferenceEquals(Current, this))
        {
            Current = null;
        }
    }

    private void Update()
    {
        if (IsFlying && (EndKeys.Any(Input.GetKeyDown) || EndButtons.Any(button => Input.GetGamepadButtonDown(button)) || Input.GetMouseButtonDown(MouseButton.Left)))
        {
            _player?.Stop();
        }
    }
}
