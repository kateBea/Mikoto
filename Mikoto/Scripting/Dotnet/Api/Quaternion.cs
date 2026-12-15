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

// Rotations, in C#. Euler angles are degrees composed Y * X * Z, Mikoto's convention
// ( math::EntityRotationMatrix ) and Unity's, so EulerAngles round-trips with the inspector.
// https://docs.unity3d.com/ScriptReference/Quaternion.html

namespace Mikoto;

public partial struct Quaternion : IEquatable<Quaternion>
{
    // Rotations within this of each other compare equal ( Unity's 1 - 1e-6 dot test ).
    private const float EqualityDot = 0.999999f;

    // Past this |sin x| the pitch is at a pole: roll folds into yaw.
    private const float GimbalLimit = 0.99999f;

    public Quaternion(float x, float y, float z, float w)
    {
        X = x;
        Y = y;
        Z = z;
        W = w;
    }

    public static Quaternion Identity => new(0f, 0f, 0f, 1f);

    public readonly Quaternion Normalized
    {
        get
        {
            var length = MathF.Sqrt(Dot(this, this));
            return length < Mathf.Epsilon ? Identity : new Quaternion(X / length, Y / length, Z / length, W / length);
        }
    }

    /// <summary>The rotation as Euler angles in degrees ( Y * X * Z ).</summary>
    public readonly Vector3 EulerAngles
    {
        get
        {
            // R = Ry * Rx * Rz gives m12 = -sin x, m02 / m22 = tan y, m10 / m11 = tan z.
            var m02 = 2f * (X * Z + W * Y);
            var m12 = 2f * (Y * Z - W * X);
            var m22 = 1f - 2f * (X * X + Y * Y);
            var m10 = 2f * (X * Y + W * Z);
            var m11 = 1f - 2f * (X * X + Z * Z);

            if (MathF.Abs(m12) > GimbalLimit)
            {
                var m20 = 2f * (X * Z - W * Y);
                var m00 = 1f - 2f * (Y * Y + Z * Z);
                return new Vector3(-MathF.Sign(m12) * 90f, MathF.Atan2(-m20, m00) * Mathf.Rad2Deg, 0f);
            }

            return new Vector3(MathF.Asin(-m12) * Mathf.Rad2Deg, MathF.Atan2(m02, m22) * Mathf.Rad2Deg, MathF.Atan2(m10, m11) * Mathf.Rad2Deg);
        }
    }

    /// <summary>A rotation from Euler angles in degrees, applied Z, then X, then Y.</summary>
    public static Quaternion Euler(float x, float y, float z) => AngleAxis(y, Vector3.Up) * AngleAxis(x, Vector3.Right) * AngleAxis(z, Vector3.Forward);

    public static Quaternion Euler(Vector3 angles) => Euler(angles.X, angles.Y, angles.Z);

    /// <summary>A rotation of angle degrees about axis.</summary>
    public static Quaternion AngleAxis(float angle, Vector3 axis)
    {
        var unit = axis.Normalized;
        var half = angle * Mathf.Deg2Rad * 0.5f;
        var sine = MathF.Sin(half);
        return new Quaternion(unit.X * sine, unit.Y * sine, unit.Z * sine, MathF.Cos(half));
    }

    /// <summary>The rotation whose forward ( +Z ) is forward and whose up is as close to up as it can be.</summary>
    public static Quaternion LookRotation(Vector3 forward, Vector3 up)
    {
        var z = forward.Normalized;
        var x = Vector3.Cross(up, z).Normalized;

        if (z.SqrMagnitude < Mathf.Epsilon || x.SqrMagnitude < Mathf.Epsilon)
        {
            return Identity;
        }

        var y = Vector3.Cross(z, x);
        return FromBasis(x, y, z);
    }

    public static Quaternion LookRotation(Vector3 forward) => LookRotation(forward, Vector3.Up);

    /// <summary>The shortest rotation taking from onto to.</summary>
    public static Quaternion FromToRotation(Vector3 from, Vector3 to)
    {
        var a = from.Normalized;
        var b = to.Normalized;
        var cosine = Vector3.Dot(a, b);

        // Opposite vectors: any perpendicular axis turns one onto the other.
        if (cosine < -EqualityDot)
        {
            var axis = Vector3.Cross(Vector3.Right, a);

            if (axis.SqrMagnitude < Mathf.Epsilon)
            {
                axis = Vector3.Cross(Vector3.Up, a);
            }

            return AngleAxis(180f, axis);
        }

        var cross = Vector3.Cross(a, b);
        return new Quaternion(cross.X, cross.Y, cross.Z, 1f + cosine).Normalized;
    }

    public static Quaternion Inverse(Quaternion value) => new(-value.X, -value.Y, -value.Z, value.W);

    public static float Dot(Quaternion a, Quaternion b) => a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W;

    /// <summary>The angle between two rotations, in degrees.</summary>
    public static float Angle(Quaternion a, Quaternion b)
    {
        var dot = MathF.Min(MathF.Abs(Dot(a, b)), 1f);
        return dot > EqualityDot ? 0f : MathF.Acos(dot) * 2f * Mathf.Rad2Deg;
    }

    /// <summary>Spherical interpolation, clamped t, along the shorter arc.</summary>
    public static Quaternion Slerp(Quaternion a, Quaternion b, float t) => SlerpUnclamped(a, b, Mathf.Clamp01(t));

    public static Quaternion SlerpUnclamped(Quaternion a, Quaternion b, float t)
    {
        var dot = Dot(a, b);

        if (dot < 0f)
        {
            b = new Quaternion(-b.X, -b.Y, -b.Z, -b.W);
            dot = -dot;
        }

        // Nearly equal rotations: the arc is a line.
        if (dot > EqualityDot)
        {
            return Lerp(a, b, t);
        }

        var angle = MathF.Acos(dot);
        var sine = MathF.Sin(angle);
        var wa = MathF.Sin((1f - t) * angle) / sine;
        var wb = MathF.Sin(t * angle) / sine;
        return new Quaternion(wa * a.X + wb * b.X, wa * a.Y + wb * b.Y, wa * a.Z + wb * b.Z, wa * a.W + wb * b.W);
    }

    /// <summary>Normalized linear interpolation, clamped t, along the shorter arc.</summary>
    public static Quaternion Lerp(Quaternion a, Quaternion b, float t)
    {
        t = Mathf.Clamp01(t);
        var sign = Dot(a, b) < 0f ? -1f : 1f;
        return new Quaternion(a.X + (sign * b.X - a.X) * t, a.Y + (sign * b.Y - a.Y) * t, a.Z + (sign * b.Z - a.Z) * t, a.W + (sign * b.W - a.W) * t).Normalized;
    }

    /// <summary>Turns from toward to by at most maxDegreesDelta.</summary>
    public static Quaternion RotateTowards(Quaternion from, Quaternion to, float maxDegreesDelta)
    {
        var angle = Angle(from, to);
        return angle < Mathf.Epsilon ? to : SlerpUnclamped(from, to, MathF.Min(1f, maxDegreesDelta / angle));
    }

    public static Quaternion operator *(Quaternion a, Quaternion b) => new(
        a.W * b.X + a.X * b.W + a.Y * b.Z - a.Z * b.Y,
        a.W * b.Y - a.X * b.Z + a.Y * b.W + a.Z * b.X,
        a.W * b.Z + a.X * b.Y - a.Y * b.X + a.Z * b.W,
        a.W * b.W - a.X * b.X - a.Y * b.Y - a.Z * b.Z);

    /// <summary>Rotates a vector: v' = v + 2w (q x v) + 2 q x (q x v), q the vector part.</summary>
    public static Vector3 operator *(Quaternion rotation, Vector3 point)
    {
        var q = new Vector3(rotation.X, rotation.Y, rotation.Z);
        var t = 2f * Vector3.Cross(q, point);
        return point + rotation.W * t + Vector3.Cross(q, t);
    }

    public static bool operator ==(Quaternion a, Quaternion b) => Dot(a, b) > EqualityDot;
    public static bool operator !=(Quaternion a, Quaternion b) => !(a == b);

    public readonly bool Equals(Quaternion other) => X == other.X && Y == other.Y && Z == other.Z && W == other.W;
    public override readonly bool Equals(object? value) => value is Quaternion other && Equals(other);
    public override readonly int GetHashCode() => HashCode.Combine(X, Y, Z, W);
    public override readonly string ToString() => $"({X:0.####}, {Y:0.####}, {Z:0.####}, {W:0.####})";

    // Shepperd's method: the largest of the four candidates keeps the division stable.
    private static Quaternion FromBasis(Vector3 x, Vector3 y, Vector3 z)
    {
        var trace = x.X + y.Y + z.Z;

        if (trace > 0f)
        {
            var s = MathF.Sqrt(trace + 1f) * 2f;
            return new Quaternion((y.Z - z.Y) / s, (z.X - x.Z) / s, (x.Y - y.X) / s, 0.25f * s);
        }

        if (x.X > y.Y && x.X > z.Z)
        {
            var s = MathF.Sqrt(1f + x.X - y.Y - z.Z) * 2f;
            return new Quaternion(0.25f * s, (y.X + x.Y) / s, (z.X + x.Z) / s, (y.Z - z.Y) / s);
        }

        if (y.Y > z.Z)
        {
            var s = MathF.Sqrt(1f + y.Y - x.X - z.Z) * 2f;
            return new Quaternion((y.X + x.Y) / s, 0.25f * s, (z.Y + y.Z) / s, (z.X - x.Z) / s);
        }

        var last = MathF.Sqrt(1f + z.Z - x.X - y.Y) * 2f;
        return new Quaternion((z.X + x.Z) / last, (z.Y + y.Z) / last, 0.25f * last, (x.Y - y.X) / last);
    }
}
