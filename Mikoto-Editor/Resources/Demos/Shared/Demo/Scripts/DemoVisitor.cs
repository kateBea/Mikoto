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

/// <summary>A key and what it does, as the interface shows them.</summary>
public readonly record struct DemoKey(string Name, string Action);

/// <summary>Who walks or flies through a demo: a character or a free camera.</summary>
public interface IDemoVisitor
{
    Vector3 Position { get; }

    /// <summary>The keys that move it.</summary>
    IReadOnlyList<DemoKey> Keys { get; }

    /// <summary>Goes to a position at once and looks at the target.</summary>
    void Visit(Vector3 position, Vector3 target);
}

/// <summary>The one that is controlled now.</summary>
public static class DemoVisitor
{
    public static IDemoVisitor? Current { get; set; }

    /// <summary>A visitor that goes away lets go of the demo.</summary>
    public static void Leave(IDemoVisitor visitor)
    {
        if (ReferenceEquals(Current, visitor))
        {
            Current = null;
        }
    }
}

/// <summary>WASD and the gamepad's sticks.</summary>
public static class DemoInput
{
    // A stick at rest is never quite at zero.
    private const float DeadZone = 0.15f;

    /// <summary>Right and forward, at most 1 long.</summary>
    public static Vector2 Move
    {
        get
        {
            Vector2 stick = ReadStick(GamepadAxis.LeftX, GamepadAxis.LeftY);
            return new Vector2(Mathf.Clamp(stick.X + Axis(Key.A, Key.D), -1, 1), Mathf.Clamp(stick.Y + Axis(Key.S, Key.W), -1, 1));
        }
    }

    /// <summary>The right stick, as a mouse moves: right and down.</summary>
    public static Vector2 Look
    {
        get
        {
            Vector2 stick = ReadStick(GamepadAxis.RightX, GamepadAxis.RightY);
            return new Vector2(stick.X, -stick.Y);
        }
    }

    private static Vector2 ReadStick(GamepadAxis horizontal, GamepadAxis vertical)
    {
        Vector2 stick = new(Input.GetGamepadAxis(horizontal), Input.GetGamepadAxis(vertical));
        return stick.Magnitude < DeadZone ? Vector2.Zero : stick;
    }

    private static float Axis(Key negative, Key positive) => (Input.GetKey(positive) ? 1 : 0) - (Input.GetKey(negative) ? 1 : 0);
}
