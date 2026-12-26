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
/// A place of a demo that its guide tells about: a box around the actor. Inside of it the interface shows its name, and the
/// guide goes to its heading. Page Up and Page Down visit one after the other.
/// </summary>
public sealed class DemoStation : Behaviour
{
    [Tooltip("A heading of the README. It's also the name that shows.")]
    public string Heading = "";

    [Tooltip("The place in the tour, from 1.")]
    public int Order;

    [Tooltip("Metres. The actor is in the middle of its floor.")]
    public Vector3 Size = new(8, 5, 8);

    [Tooltip("Where a visitor stands, from the actor.")]
    public Vector3 Stand = new(0, 0, 3);

    [Tooltip("What a visitor looks at, from the actor.")]
    public Vector3 Target = new(0, 1.2f, 0);

    private static readonly List<DemoStation> Stations = [];

    /// <summary>All of the scene, in the order of the tour.</summary>
    public static IReadOnlyList<DemoStation> All => Stations;

    /// <summary>The nearest one around a position; null outside of all.</summary>
    public static DemoStation? Find(Vector3 position) => Stations.Where(station => station.Contains(position)).MinBy(station => (station.Transform.Position - position).Magnitude);

    private void OnEnable()
    {
        Stations.Add(this);
        Stations.Sort((left, right) => left.Order.CompareTo(right.Order));
    }

    private void OnDisable() => Stations.Remove(this);

    /// <summary>Takes the visitor to a station, unless they are there already: for controls whose effect is only seen there.</summary>
    public static void GoTo(string heading)
    {
        if (DemoVisitor.Current is { } visitor && Stations.Find(station => station.Heading == heading) is { } station && !station.Contains(visitor.Position))
        {
            station.Visit(visitor);
        }
    }

    public void Visit(IDemoVisitor visitor) => visitor.Visit(Transform.TransformPoint(Stand), Transform.TransformPoint(Target));

    private bool Contains(Vector3 position)
    {
        Vector3 inside = Transform.InverseTransformPoint(position);
        return MathF.Abs(inside.X) <= Size.X / 2 && MathF.Abs(inside.Z) <= Size.Z / 2 && inside.Y >= -Size.Y / 10 && inside.Y <= Size.Y;
    }
}
