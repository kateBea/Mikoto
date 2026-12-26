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

/// <summary>A flat picture in the world, around an actor that faces the way the picture does.</summary>
/// <param name="transform">The actor's.</param>
/// <param name="size">In meters.</param>
/// <param name="pixels">Of the texture on it.</param>
public sealed class ShaderLabBoard(Transform transform, Vector2 size, Vector2 pixels)
{
    private const int Corners = 6;

    /// <summary>Draws it with a shader that places its corners with Board.slang.</summary>
    public void Draw(ShaderMaterial look)
    {
        look.Set("center", transform.Position);
        look.Set("right", transform.Right * (size.X * 0.5f));
        look.Set("up", transform.Up * (size.Y * 0.5f));
        Graphics.DrawProcedural(look, Corners, 1, transform.Position, Vector3.One * size.Magnitude);
    }

    /// <summary>The pixel that someone looks at, or nothing when they look past the board.</summary>
    public Vector2? FindPixel(Transform eye)
    {
        Vector3 from = transform.InverseTransformPoint(eye.Position);

        // A camera looks against its own Z axis.
        Vector3 way = transform.InverseTransformDirection(-eye.Forward);

        // The picture is on the side the actor's Z axis points to.
        if (from.Z <= 0f || way.Z >= -Mathf.Epsilon)
        {
            return null;
        }

        Vector3 place = from - way * (from.Z / way.Z);
        Vector2 uv = new(place.X / size.X + 0.5f, 0.5f - place.Y / size.Y);
        return uv.X is >= 0f and <= 1f && uv.Y is >= 0f and <= 1f ? new Vector2(uv.X * pixels.X, uv.Y * pixels.Y) : null;
    }
}
