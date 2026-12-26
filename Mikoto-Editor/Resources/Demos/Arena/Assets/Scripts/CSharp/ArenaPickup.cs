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

/// <summary>Health for the first player who comes by and needs it. It is there again after a while.</summary>
public sealed class ArenaPickup : Behaviour
{
    private const float Reach = 1.2f;
    private const float DegreesPerSecond = 90f;

    public int Amount = 50;
    public float ReturnSeconds = 12f;

    [Replicated(OnChanged = nameof(OnTaken))]
    [HideInInspector]
    public bool IsTaken;

    private ArenaGame _game = null!;
    private Transform _picture = null!;
    private float _away;

    private void Awake()
    {
        _game = Actor.Find("Game")!.GetComponent<ArenaGame>()!;
        _picture = Transform.Find("Picture")!;
    }

    private void Update()
    {
        _picture.Rotate(new Vector3(0f, DegreesPerSecond * Time.DeltaTime, 0f));

        if (!Network.IsServer)
        {
            return;
        }

        if (IsTaken)
        {
            _away -= Time.DeltaTime;
            IsTaken = _away > 0f;
            return;
        }

        foreach (ArenaPlayer player in _game.Players)
        {
            if (!player.IsDown && player.Health < ArenaPlayer.FullHealth && (player.Transform.Position - Transform.Position).Magnitude < Reach)
            {
                player.Health = Math.Min(player.Health + Amount, ArenaPlayer.FullHealth);
                IsTaken = true;
                _away = ReturnSeconds;
                return;
            }
        }
    }

    private void OnTaken(bool before)
    {
        _picture.Actor.SetActive(!IsTaken);

        if (IsTaken)
        {
            GetComponent<AudioSource>()!.Play();
        }
    }
}
