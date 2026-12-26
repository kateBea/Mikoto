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

/// <summary>A door everybody may use. Only whether it is open travels; every machine slides it by itself.</summary>
public sealed class ArenaDoor : Behaviour
{
    private const float Reach = 4f;

    [Tooltip("How far it slides, in meters.")]
    public Vector3 Way = new(0f, 2.3f, 0f);

    public float Speed = 4f;

    [Replicated(OnChanged = nameof(OnMoved))]
    [HideInInspector]
    public bool IsOpen;

    private Vector3 _closed;

    /// <summary>On the server: a player wants to open or close it, and has to stand beside it.</summary>
    [ServerCall(RequiresOwner = false)]
    public void Use()
    {
        Actor? player = Network.IsOnline ? Network.FindPlayerActor(Network.Caller) : null;

        if (player is null || (player.Transform!.Position - _closed).Magnitude < Reach)
        {
            IsOpen = !IsOpen;
        }
    }

    private void Awake() => _closed = Transform.Position;

    private void Update()
    {
        Vector3 way = (IsOpen ? _closed + Way : _closed) - Transform.Position;
        float step = Speed * Time.DeltaTime;
        Transform.Position += way.Magnitude <= step ? way : way.Normalized * step;
    }

    private void OnMoved(bool before) => GetComponent<AudioSource>()!.Play();
}
