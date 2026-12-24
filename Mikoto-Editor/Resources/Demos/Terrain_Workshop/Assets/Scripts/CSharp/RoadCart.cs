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
/// Drives its actor along a spline and back at an even speed: <see cref="Spline.Advance"/> steps in
/// metres however the points are spaced, and the terrain gives the height and the lean.
/// </summary>
public sealed class RoadCart : Behaviour
{
    public string SplineName = "Road spline";

    [Tooltip("Metres per second.")]
    public float Speed = 3f;

    [Tooltip("Metres to the right of the spline's middle.")]
    public float Lane = 1.7f;

    [Tooltip("Seconds at each end.")]
    public float Wait = 2f;

    [Tooltip("How quickly it leans and turns.")]
    public float Smoothing = 5f;

    // Places are point numbers: this is as good as at the end.
    private const float EndMargin = 0.001f;

    private Spline? _spline;
    private float _place;
    private float _waited;
    private bool _returning;

    private void Start()
    {
        _spline = Actor.Find(SplineName)?.GetComponent<Spline>();
    }

    private void Update()
    {
        if (_spline is null)
        {
            return;
        }

        float end = _returning ? 0f : _spline.End;
        float next = _spline.Advance(_place, (_returning ? -Speed : Speed) * Time.DeltaTime);

        if (Mathf.Abs(next - end) < EndMargin)
        {
            _waited += Time.DeltaTime;

            if (_waited >= Wait)
            {
                _waited = 0f;
                _returning = !_returning;
                _place = _returning ? _spline.End - EndMargin * 2f : EndMargin * 2f;
            }

            return;
        }

        _place = next;

        Vector3 along = _spline.GetDirection(_place) * (_returning ? -1f : 1f);
        along.Y = 0f;
        along = along.Normalized;
        Vector3 right = Vector3.Cross(along, Vector3.Up);
        Vector3 position = _spline.GetPosition(_place) + right * Lane;
        position.Y = Terrain.GetHeight(position);

        Vector3 up = Terrain.GetNormal(position);
        Quaternion target = Quaternion.LookRotation(along, up);
        float share = 1f - MathF.Exp(-Smoothing * Time.DeltaTime);
        Transform.Rotation = Quaternion.Slerp(Transform.Rotation, target, share);
        Transform.Position = position;
    }
}
