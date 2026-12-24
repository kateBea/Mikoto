using System.Globalization;
using Mikoto;

/// <summary>The shop: a world panel on the kiosk, clicked in the world. Each stock row is a
/// record of a data list with a buy( i ) button; prices grey out while coins fall short.</summary>
public sealed class ShopPanel : Behaviour
{
    private const int CrystalPrice = 5;

    private static readonly (string Name, string Description, string Color, int Price)[] Stock =
    {
        ("Potion", "Restores 40 HP.", "#e0563b", 3),
        ("Lantern", "Lights the way. Mostly decorative.", "#ffd27a", 8),
        ("Boots", "Look fast. Are not.", "#7e8cff", 12),
        ("Crown", "Proof that you finished the demo.", "#ffe066", 30),
    };

    private UiDocument? _ui;

    private void Start()
    {
        _ui = Actor.GetComponent<UiDocument>();

        if (_ui == null)
        {
            return;
        }

        _ui.SetListCount("stock", (uint)Stock.Length);

        for (var index = 0; index < Stock.Length; ++index)
        {
            var row = (uint)index;
            _ui.SetListString("stock", row, "name", Stock[index].Name);
            _ui.SetListNumber("stock", row, "price", Stock[index].Price);
            _ui.SetListString("stock", row, "color", Stock[index].Color);
        }
    }

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        if (GameState.Mode == GameMode.Playing)
        {
            if (_ui.WasClicked("sell"))
            {
                Sell();
            }

            while (_ui.TakeEvent("buy"))
            {
                if (int.TryParse(_ui.EventArgument, NumberStyles.Integer, CultureInfo.InvariantCulture, out var index) && index >= 0 && index < Stock.Length)
                {
                    Buy(index);
                }
            }
        }

        _ui.SetNumber("coins", GameState.Coins);
    }

    private void Sell()
    {
        if (GameState.Crystals == 0)
        {
            _ui!.SetString("message", "No crystals to sell. Find some!");
            return;
        }

        var earned = GameState.Crystals * CrystalPrice;
        GameState.Coins += earned;
        GameState.Crystals = 0;
        _ui!.SetString("message", $"Sold for {earned} coins.");
        GameState.Toast($"+{earned} coins");
    }

    private void Buy(int index)
    {
        var (name, description, color, price) = Stock[index];

        if (GameState.Coins < price)
        {
            _ui!.SetString("message", $"The {name} costs {price} coins.");
            return;
        }

        GameState.Coins -= price;
        GameState.AddItem(new Item(name, description, color));
        _ui!.SetString("message", $"Bought the {name}. See it with I.");
        GameState.Toast($"New item: {name}");
    }
}
