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

// Vector arithmetic in C#: the fields come from ScriptApi.g.cs, the maths stays on this side
// of the native boundary. Members follow Unity's Vector2/3/4 in .NET casing.
// https://docs.unity3d.com/ScriptReference/Vector3.html

namespace Mikoto;

public partial struct Vector2 : IEquatable<Vector2>
{
    public Vector2(float x, float y)
    {
        X = x;
        Y = y;
    }

    public static Vector2 Zero => new(0f, 0f);
    public static Vector2 One => new(1f, 1f);
    public static Vector2 Up => new(0f, 1f);
    public static Vector2 Right => new(1f, 0f);

    public readonly float Magnitude => MathF.Sqrt(SqrMagnitude);
    public readonly float SqrMagnitude => X * X + Y * Y;
    public readonly Vector2 Normalized => Magnitude > Mathf.Epsilon ? this / Magnitude : Zero;

    public static float Dot(Vector2 a, Vector2 b) => a.X * b.X + a.Y * b.Y;
    public static float Distance(Vector2 a, Vector2 b) => (a - b).Magnitude;
    public static Vector2 Lerp(Vector2 a, Vector2 b, float t) => LerpUnclamped(a, b, Mathf.Clamp01(t));
    public static Vector2 LerpUnclamped(Vector2 a, Vector2 b, float t) => a + (b - a) * t;
    public static Vector2 Scale(Vector2 a, Vector2 b) => new(a.X * b.X, a.Y * b.Y);

    public static Vector2 operator +(Vector2 a, Vector2 b) => new(a.X + b.X, a.Y + b.Y);
    public static Vector2 operator -(Vector2 a, Vector2 b) => new(a.X - b.X, a.Y - b.Y);
    public static Vector2 operator -(Vector2 value) => new(-value.X, -value.Y);
    public static Vector2 operator *(Vector2 a, float b) => new(a.X * b, a.Y * b);
    public static Vector2 operator *(float a, Vector2 b) => b * a;
    public static Vector2 operator /(Vector2 a, float b) => new(a.X / b, a.Y / b);

    // Unity compares vectors with a tolerance, so values that went through float maths still match.
    public static bool operator ==(Vector2 a, Vector2 b) => (a - b).SqrMagnitude < Mathf.ComparisonEpsilon;
    public static bool operator !=(Vector2 a, Vector2 b) => !(a == b);

    public readonly bool Equals(Vector2 other) => X == other.X && Y == other.Y;
    public override readonly bool Equals(object? value) => value is Vector2 other && Equals(other);
    public override readonly int GetHashCode() => HashCode.Combine(X, Y);
    public override readonly string ToString() => $"({X:0.###}, {Y:0.###})";

    public static implicit operator Vector3(Vector2 value) => new(value.X, value.Y, 0f);
}

public partial struct Vector3 : IEquatable<Vector3>
{
    public Vector3(float x, float y, float z)
    {
        X = x;
        Y = y;
        Z = z;
    }

    public static Vector3 Zero => new(0f, 0f, 0f);
    public static Vector3 One => new(1f, 1f, 1f);
    public static Vector3 Up => new(0f, 1f, 0f);
    public static Vector3 Down => new(0f, -1f, 0f);
    public static Vector3 Right => new(1f, 0f, 0f);
    public static Vector3 Left => new(-1f, 0f, 0f);
    public static Vector3 Forward => new(0f, 0f, 1f);
    public static Vector3 Back => new(0f, 0f, -1f);

    public readonly float Magnitude => MathF.Sqrt(SqrMagnitude);
    public readonly float SqrMagnitude => X * X + Y * Y + Z * Z;
    public readonly Vector3 Normalized => Magnitude > Mathf.Epsilon ? this / Magnitude : Zero;

    public static float Dot(Vector3 a, Vector3 b) => a.X * b.X + a.Y * b.Y + a.Z * b.Z;
    public static Vector3 Cross(Vector3 a, Vector3 b) => new(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X);
    public static float Distance(Vector3 a, Vector3 b) => (a - b).Magnitude;
    public static Vector3 Lerp(Vector3 a, Vector3 b, float t) => LerpUnclamped(a, b, Mathf.Clamp01(t));
    public static Vector3 LerpUnclamped(Vector3 a, Vector3 b, float t) => a + (b - a) * t;
    public static Vector3 Scale(Vector3 a, Vector3 b) => new(a.X * b.X, a.Y * b.Y, a.Z * b.Z);
    public static Vector3 Project(Vector3 vector, Vector3 normal) => normal * (Dot(vector, normal) / MathF.Max(normal.SqrMagnitude, Mathf.Epsilon));
    public static Vector3 ProjectOnPlane(Vector3 vector, Vector3 normal) => vector - Project(vector, normal);
    public static Vector3 Reflect(Vector3 direction, Vector3 normal) => direction - 2f * Dot(direction, normal) * normal;
    public static Vector3 ClampMagnitude(Vector3 vector, float maxLength) => vector.SqrMagnitude > maxLength * maxLength ? vector.Normalized * maxLength : vector;

    /// <summary>The unsigned angle between two vectors, in degrees.</summary>
    public static float Angle(Vector3 from, Vector3 to)
    {
        var denominator = MathF.Sqrt(from.SqrMagnitude * to.SqrMagnitude);
        return denominator < Mathf.Epsilon ? 0f : MathF.Acos(Mathf.Clamp(Dot(from, to) / denominator, -1f, 1f)) * Mathf.Rad2Deg;
    }

    /// <summary>Moves current toward target by at most maxDistanceDelta, without overshooting.</summary>
    public static Vector3 MoveTowards(Vector3 current, Vector3 target, float maxDistanceDelta)
    {
        var toTarget = target - current;
        var distance = toTarget.Magnitude;
        return distance <= maxDistanceDelta || distance < Mathf.Epsilon ? target : current + toTarget / distance * maxDistanceDelta;
    }

    /// <summary>Unity's SmoothDamp: a critically damped spring toward target ( Game Programming Gems 4, 1.10 ).</summary>
    public static Vector3 SmoothDamp(Vector3 current, Vector3 target, ref Vector3 velocity, float smoothTime, float deltaTime)
    {
        var x = Mathf.SmoothDamp(current.X, target.X, ref velocity.X, smoothTime, deltaTime);
        var y = Mathf.SmoothDamp(current.Y, target.Y, ref velocity.Y, smoothTime, deltaTime);
        var z = Mathf.SmoothDamp(current.Z, target.Z, ref velocity.Z, smoothTime, deltaTime);
        return new Vector3(x, y, z);
    }

    public static Vector3 operator +(Vector3 a, Vector3 b) => new(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
    public static Vector3 operator -(Vector3 a, Vector3 b) => new(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
    public static Vector3 operator -(Vector3 value) => new(-value.X, -value.Y, -value.Z);
    public static Vector3 operator *(Vector3 a, float b) => new(a.X * b, a.Y * b, a.Z * b);
    public static Vector3 operator *(float a, Vector3 b) => b * a;
    public static Vector3 operator /(Vector3 a, float b) => new(a.X / b, a.Y / b, a.Z / b);

    public static bool operator ==(Vector3 a, Vector3 b) => (a - b).SqrMagnitude < Mathf.ComparisonEpsilon;
    public static bool operator !=(Vector3 a, Vector3 b) => !(a == b);

    public readonly bool Equals(Vector3 other) => X == other.X && Y == other.Y && Z == other.Z;
    public override readonly bool Equals(object? value) => value is Vector3 other && Equals(other);
    public override readonly int GetHashCode() => HashCode.Combine(X, Y, Z);
    public override readonly string ToString() => $"({X:0.###}, {Y:0.###}, {Z:0.###})";

    public static implicit operator Vector2(Vector3 value) => new(value.X, value.Y);
}

public partial struct Vector4 : IEquatable<Vector4>
{
    public Vector4(float x, float y, float z, float w)
    {
        X = x;
        Y = y;
        Z = z;
        W = w;
    }

    public static Vector4 Zero => new(0f, 0f, 0f, 0f);
    public static Vector4 One => new(1f, 1f, 1f, 1f);

    public readonly float Magnitude => MathF.Sqrt(SqrMagnitude);
    public readonly float SqrMagnitude => X * X + Y * Y + Z * Z + W * W;
    public readonly Vector4 Normalized => Magnitude > Mathf.Epsilon ? this / Magnitude : Zero;

    public static float Dot(Vector4 a, Vector4 b) => a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W;
    public static Vector4 Lerp(Vector4 a, Vector4 b, float t) => a + (b - a) * Mathf.Clamp01(t);

    public static Vector4 operator +(Vector4 a, Vector4 b) => new(a.X + b.X, a.Y + b.Y, a.Z + b.Z, a.W + b.W);
    public static Vector4 operator -(Vector4 a, Vector4 b) => new(a.X - b.X, a.Y - b.Y, a.Z - b.Z, a.W - b.W);
    public static Vector4 operator -(Vector4 value) => new(-value.X, -value.Y, -value.Z, -value.W);
    public static Vector4 operator *(Vector4 a, float b) => new(a.X * b, a.Y * b, a.Z * b, a.W * b);
    public static Vector4 operator *(float a, Vector4 b) => b * a;
    public static Vector4 operator /(Vector4 a, float b) => new(a.X / b, a.Y / b, a.Z / b, a.W / b);

    public static bool operator ==(Vector4 a, Vector4 b) => (a - b).SqrMagnitude < Mathf.ComparisonEpsilon;
    public static bool operator !=(Vector4 a, Vector4 b) => !(a == b);

    public readonly bool Equals(Vector4 other) => X == other.X && Y == other.Y && Z == other.Z && W == other.W;
    public override readonly bool Equals(object? value) => value is Vector4 other && Equals(other);
    public override readonly int GetHashCode() => HashCode.Combine(X, Y, Z, W);
    public override readonly string ToString() => $"({X:0.###}, {Y:0.###}, {Z:0.###}, {W:0.###})";
}
