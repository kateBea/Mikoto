using Mikoto;

/// <summary>The HUD and the play around it: crystals to pick up, red pads that hurt, the guide to
/// talk to. Values reach the page through the data model; notifications are a data list.</summary>
public sealed class Hud : Behaviour
{
    // Walking this close picks a crystal up; this close to the guide offers a talk.
    private const float PickupRadius = 1.0f;
    private const float TalkRadius = 2.5f;

    // A red pad hurts this much per second within this distance of its centre.
    private const float HazardDamage = 25.0f;
    private const float HazardRadius = 1.5f;

    private const int CrystalCount = 8;
    private const int HazardCount = 2;
    private const float CrystalSpin = 90.0f;

    private UiDocument? _ui;
    private Transform? _player;
    private Transform? _guide;
    private readonly Actor?[] _crystals = new Actor?[CrystalCount];
    private readonly Transform?[] _hazards = new Transform?[HazardCount];

    private void Start()
    {
        _ui = Actor.GetComponent<UiDocument>();
        _player = Actor.Find("Player / WASD walk, Shift run, Space jump")?.Transform;
        _guide = Actor.Find("Guide")?.Transform;

        for (var index = 0; index < CrystalCount; ++index)
        {
            _crystals[index] = Actor.Find($"Crystal {index + 1}");
        }

        for (var index = 0; index < HazardCount; ++index)
        {
            _hazards[index] = Actor.Find($"Hazard {index + 1}")?.Transform;
        }
    }

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        _ui.Visible = GameState.Mode != GameMode.Title;

        if (GameState.Mode == GameMode.Playing && _player != null)
        {
            Play(_player.Position);
        }
        else
        {
            _ui.SetString("prompt", "");
            _ui.SetBool("hurt", false);
        }

        _ui.SetNumber("health", GameState.Health);
        _ui.SetNumber("crystals", GameState.Crystals);
        _ui.SetNumber("coins", GameState.Coins);
        _ui.SetString("objective", Objective());
        ShowToasts();
    }

    private void Play(Vector3 player)
    {
        for (var index = 0; index < CrystalCount; ++index)
        {
            var crystal = _crystals[index];

            if (crystal == null || !crystal.ActiveSelf || crystal.Transform is not { } transform)
            {
                continue;
            }

            transform.Rotate(new Vector3(0, CrystalSpin * Time.DeltaTime, 0));

            if (Vector3.Distance(transform.Position, player) < PickupRadius)
            {
                crystal.SetActive(false);
                ++GameState.Crystals;
                GameState.Toast($"Crystal {GameState.Crystals} of {CrystalCount}");
            }
        }

        var hurt = false;

        foreach (var hazard in _hazards)
        {
            if (hazard != null && Vector3.Distance(hazard.Position, player) < HazardRadius)
            {
                hurt = true;
            }
        }

        if (hurt)
        {
            GameState.Damage(HazardDamage * Time.DeltaTime);
        }

        _ui!.SetBool("hurt", hurt);

        var nearGuide = _guide != null && Vector3.Distance(_guide.Position, player) < TalkRadius;
        _ui.SetString("prompt", nearGuide ? "Press E to talk" : "");

        if (nearGuide && Input.GetKeyDown(Key.E))
        {
            GameState.SetMode(GameMode.Dialogue);
        }

        if (GameState.Health <= 0.0f)
        {
            GameState.Toast("Knocked out! Back to full health.");
            GameState.Heal(GameState.MaxHealth);
        }
    }

    private static string Objective()
    {
        if (GameState.Crystals < CrystalCount)
        {
            return $"Collect the crystals ( {GameState.Crystals} / {CrystalCount} )";
        }

        return GameState.Items.Exists(item => item.Name == "Crown") ? "You have the crown. Well played!" : "Sell the crystals and buy the crown";
    }

    // The data list mirrors the live notifications; new records slide in ( their animation ).
    private void ShowToasts()
    {
        GameState.Toasts.RemoveAll(toast => toast.Until <= Time.UnscaledElapsed);

        _ui!.SetListCount("toasts", (uint)GameState.Toasts.Count);

        for (var index = 0; index < GameState.Toasts.Count; ++index)
        {
            _ui.SetListString("toasts", (uint)index, "text", GameState.Toasts[index].Text);
        }
    }
}
