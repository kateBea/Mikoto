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

// Scalar maths and colours, after Unity's Mathf and Color.
// https://docs.unity3d.com/ScriptReference/Mathf.html

namespace Mikoto;

public static class Mathf
{
    public const float PI = MathF.PI;
    public const float Deg2Rad = MathF.PI / 180f;
    public const float Rad2Deg = 180f / MathF.PI;

    /// <summary>Lengths below this count as zero ( normalizing, look directions ).</summary>
    public const float Epsilon = 1e-6f;

    /// <summary>Squared distances below this make vectors equal ( Unity's == tolerance ).</summary>
    public const float ComparisonEpsilon = 1e-10f;

    // Approximately's tolerance: relative, with an absolute floor for values near zero.
    private const float RelativeTolerance = 1e-6f;
    private const float AbsoluteTolerance = 1e-8f;

    // SmoothDamp's polynomial approximation of exp( -x ) ( Game Programming Gems 4, 1.10 ).
    private const float DampLinear = 0.48f;
    private const float DampSquare = 0.235f;

    public static float Clamp(float value, float min, float max) => value < min ? min : value > max ? max : value;
    public static int Clamp(int value, int min, int max) => value < min ? min : value > max ? max : value;
    public static float Clamp01(float value) => Clamp(value, 0f, 1f);

    public static float Lerp(float a, float b, float t) => a + (b - a) * Clamp01(t);
    public static float LerpUnclamped(float a, float b, float t) => a + (b - a) * t;
    public static float InverseLerp(float a, float b, float value) => a == b ? 0f : Clamp01((value - a) / (b - a));

    /// <summary>Hermite interpolation from from to to: zero slope at both ends.</summary>
    public static float SmoothStep(float from, float to, float t)
    {
        t = Clamp01(t);
        t = t * t * (3f - 2f * t);
        return from + (to - from) * t;
    }

    public static float MoveTowards(float current, float target, float maxDelta) =>
        MathF.Abs(target - current) <= maxDelta ? target : current + MathF.Sign(target - current) * maxDelta;

    /// <summary>A critically damped spring toward target; velocity carries between calls.</summary>
    public static float SmoothDamp(float current, float target, ref float velocity, float smoothTime, float deltaTime)
    {
        smoothTime = MathF.Max(Epsilon, smoothTime);
        var omega = 2f / smoothTime;
        var x = omega * deltaTime;
        var exp = 1f / (1f + x + DampLinear * x * x + DampSquare * x * x * x);
        var change = current - target;
        var temp = (velocity + omega * change) * deltaTime;
        velocity = (velocity - omega * temp) * exp;
        var result = target + (change + temp) * exp;

        // Never overshoot the target.
        if (target - current > 0f == result > target)
        {
            result = target;
            velocity = (result - target) / MathF.Max(deltaTime, Epsilon);
        }

        return result;
    }

    public static bool Approximately(float a, float b) =>
        MathF.Abs(b - a) < MathF.Max(RelativeTolerance * MathF.Max(MathF.Abs(a), MathF.Abs(b)), AbsoluteTolerance);

    /// <summary>value wrapped into [0, length).</summary>
    public static float Repeat(float value, float length) => Clamp(value - MathF.Floor(value / length) * length, 0f, length);

    /// <summary>value bounced between 0 and length.</summary>
    public static float PingPong(float value, float length)
    {
        value = Repeat(value, length * 2f);
        return length - MathF.Abs(value - length);
    }

    /// <summary>The shortest difference between two angles in degrees, in [-180, 180].</summary>
    public static float DeltaAngle(float current, float target)
    {
        var delta = Repeat(target - current, 360f);
        return delta > 180f ? delta - 360f : delta;
    }

    public static float LerpAngle(float a, float b, float t) => a + DeltaAngle(a, b) * Clamp01(t);

    public static float Sign(float value) => value >= 0f ? 1f : -1f;
    public static float Abs(float value) => MathF.Abs(value);
    public static float Min(float a, float b) => MathF.Min(a, b);
    public static float Max(float a, float b) => MathF.Max(a, b);
    public static float Sqrt(float value) => MathF.Sqrt(value);
    public static float Pow(float value, float power) => MathF.Pow(value, power);
    public static float Sin(float radians) => MathF.Sin(radians);
    public static float Cos(float radians) => MathF.Cos(radians);
    public static float Tan(float radians) => MathF.Tan(radians);
    public static float Atan2(float y, float x) => MathF.Atan2(y, x);
    public static float Floor(float value) => MathF.Floor(value);
    public static float Ceil(float value) => MathF.Ceiling(value);
    public static float Round(float value) => MathF.Round(value);
    public static int FloorToInt(float value) => (int)MathF.Floor(value);
    public static int CeilToInt(float value) => (int)MathF.Ceiling(value);
    public static int RoundToInt(float value) => (int)MathF.Round(value);
}

public partial struct Color : IEquatable<Color>
{
    public Color(float r, float g, float b, float a = 1f)
    {
        R = r;
        G = g;
        B = b;
        A = a;
    }

    public static Color White => new(1f, 1f, 1f);
    public static Color Black => new(0f, 0f, 0f);
    public static Color Red => new(1f, 0f, 0f);
    public static Color Green => new(0f, 1f, 0f);
    public static Color Blue => new(0f, 0f, 1f);
    public static Color Yellow => new(1f, 0.92f, 0.016f);
    public static Color Clear => new(0f, 0f, 0f, 0f);

    public static Color Lerp(Color a, Color b, float t)
    {
        t = Mathf.Clamp01(t);
        return new Color(a.R + (b.R - a.R) * t, a.G + (b.G - a.G) * t, a.B + (b.B - a.B) * t, a.A + (b.A - a.A) * t);
    }

    public static Color operator +(Color a, Color b) => new(a.R + b.R, a.G + b.G, a.B + b.B, a.A + b.A);
    public static Color operator *(Color a, Color b) => new(a.R * b.R, a.G * b.G, a.B * b.B, a.A * b.A);
    public static Color operator *(Color a, float b) => new(a.R * b, a.G * b, a.B * b, a.A * b);

    public readonly bool Equals(Color other) => R == other.R && G == other.G && B == other.B && A == other.A;
    public override readonly bool Equals(object? value) => value is Color other && Equals(other);
    public override readonly int GetHashCode() => HashCode.Combine(R, G, B, A);
    public override readonly string ToString() => $"RGBA({R:0.###}, {G:0.###}, {B:0.###}, {A:0.###})";
}
