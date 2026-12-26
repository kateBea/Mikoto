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
/// Lets everybody in: the server gives each player a character once their machine has the scene, and takes it away when they
/// leave. Without a game on the network there is one player, and everything else works the same.
/// </summary>
public sealed class ArenaGame : Behaviour
{
    private const string PlayerPrefab = "Assets/Prefabs/Player.mktprefab";
    private const int StartCount = 4;
    private const int DoorCount = 2;
    private const float SearchSeconds = 3f;
    private const float HitSeconds = 0.15f;

    [Tooltip("The other machine, for Connect.")]
    public string Address = "127.0.0.1";

    public int Port = 7777;

    [Tooltip("Let machines on this network find the game.")]
    public bool Announces = true;

    private readonly List<ArenaPlayer> _players = [];
    private readonly List<ArenaDoor> _doors = [];
    private readonly List<Vector3> _starts = [];
    private UiDocument _document = null!;
    private Actor? _alone;
    private string _news = "";
    private float _search;
    private float _hit;

    public IReadOnlyList<ArenaPlayer> Players => _players;

    public IReadOnlyList<ArenaDoor> Doors => _doors;

    /// <summary>The character this machine steers.</summary>
    public ArenaPlayer? Mine => _players.Find(player => player.IsMine);

    public void Add(ArenaPlayer player) => _players.Add(player);

    public void Remove(ArenaPlayer player) => _players.Remove(player);

    /// <summary>Players start in different corners.</summary>
    public Vector3 GetStart(int player) => _starts[Math.Max(player - 1, 0) % _starts.Count];

    /// <summary>This machine's player has hit something.</summary>
    public void ShowHit() => _hit = HitSeconds;

    private void Awake()
    {
        _document = GetComponent<UiDocument>()!;

        for (int index = 1; index <= StartCount; ++index)
        {
            _starts.Add(Actor.Find($"Start {index}")!.Transform!.Position);
        }

        for (int index = 1; index <= DoorCount; ++index)
        {
            _doors.Add(Actor.Find($"Door {index}")!.GetComponent<ArenaDoor>()!);
        }

        if (Network.LocalName.Length == 0)
        {
            Network.LocalName = Environment.UserName;
        }

        foreach ((string key, string action) in new[] { ("WASD", "Walk"), ("Shift", "Run"), ("Space", "Jump"), ("Left mouse", "Shoot"), ("Right mouse", "Look and aim"), ("E", "Use a door") })
        {
            Demo.AddKey(key, action);
        }

        Demo.AddControls(panel =>
        {
            panel.Readout("Game", Describe);
            panel.Readout("Score", DescribeScore);
            panel.Button("Host a game", Host);
            panel.Button("Find a game on this network", Search);
            panel.Button($"Connect to {Address}", () => Connect(Address));
            panel.Button("Leave the game", Leave);
        });
    }

    private void Start()
    {
        // In a game on the network the server hears OnPlayerReady for everybody, itself included.
        if (!Network.IsOnline)
        {
            _alone = MakePlayer(0);
        }
    }

    private void OnPlayerReady(int player) => MakePlayer(player);

    private void OnPlayerLeft(int player)
    {
        if (Network.IsServer)
        {
            Actor.Destroy(Network.FindPlayerActor(player));
        }
    }

    private void OnDisconnected(string reason)
    {
        Debug.Log(reason);
        SceneManager.LoadScene(SceneManager.ActiveScene);
    }

    private void Update()
    {
        if (_search > 0f)
        {
            _search -= Time.UnscaledDeltaTime;

            if (Network.GameCount > 0)
            {
                Connect(Network.GetGameAddress(0));
            }
            else if (_search <= 0f)
            {
                _news = "No game was found.";
            }
        }

        ShowState();
    }

    private Actor MakePlayer(int player)
    {
        Actor actor = Actor.InstantiatePrefab(PlayerPrefab, GetStart(player), Quaternion.Identity)!;
        actor.GetComponent<NetworkActor>()!.Owner = player;
        actor.GetComponent<ArenaPlayer>()!.PlayerName = player == 0 ? "" : Network.GetPlayerName(player);
        return actor;
    }

    private void Host()
    {
        if (Network.IsOnline)
        {
            return;
        }

        Network.AnnouncedName = Announces ? $"{Network.LocalName}'s arena" : "";
        LeaveAlone();

        if (Network.Host(Port))
        {
            _news = "";
            return;
        }

        _news = $"Port {Port} is in use.";
        _alone = MakePlayer(0);
    }

    private void Search()
    {
        if (!Network.IsOnline)
        {
            Network.SearchGames();
            _search = SearchSeconds;
            _news = "Looking for a game...";
        }
    }

    // The scene of that game loads next, so there is nothing to clean up here.
    private void Connect(string address)
    {
        _search = 0f;
        _news = Network.IsOnline || Network.Connect(address) ? "" : $"{address} is no address.";
    }

    private void Leave()
    {
        if (Network.IsOnline)
        {
            Network.Leave();
            SceneManager.LoadScene(SceneManager.ActiveScene);
        }
    }

    private void LeaveAlone()
    {
        Actor.Destroy(_alone);
        _alone = null;
    }

    private void ShowState()
    {
        _hit = Mathf.Max(_hit - Time.DeltaTime, 0f);

        if (!_document.IsLoaded)
        {
            return;
        }

        ArenaPlayer? mine = Mine;
        _document.SetClass("crosshair", "off", mine is null || mine.IsDown);
        _document.SetClass("crosshair", "hit", _hit > 0f);
        _document.SetClass("health", "off", mine is null);
        _document.SetStyle("health-bar", "width", $"{mine?.Health ?? 0}%");
        _document.SetText("message", Network.IsJoining ? "Joining..." : mine is { IsDown: true } ? "You are out for a moment." : "");
    }

    private string Describe()
    {
        if (_news.Length > 0)
        {
            return _news;
        }

        if (!Network.IsOnline)
        {
            return "Alone";
        }

        return Network.IsServer
            ? $"{Network.PlayerCount} players, this machine decides"
            : $"{Network.PlayerCount} players, {Network.GetPlayerRoundTrip(Network.LocalPlayer) * 1000f:0} ms to the server";
    }

    private string DescribeScore() => string.Join("\n", _players.OrderByDescending(player => player.Score).Select(player => $"{player.ShownName}: {player.Score}"));
}
