using System.Globalization;
using Mikoto;

/// <summary>The inventory: I opens it. The slots are a data list ( data-for ); clicking one calls
/// select( i ), taken here with TakeEvent and its EventArgument. Use applies the item.</summary>
public sealed class InventoryWindow : Behaviour
{
    private const float PotionHealing = 40.0f;

    private UiDocument? _ui;
    private int _selected = -1;

    private void Start() => _ui = Actor.GetComponent<UiDocument>();

    private void Update()
    {
        if (_ui == null)
        {
            return;
        }

        if (Input.GetKeyDown(Key.I) && GameState.Mode is GameMode.Playing or GameMode.Inventory)
        {
            GameState.SetMode(GameState.Mode == GameMode.Inventory ? GameMode.Playing : GameMode.Inventory);
        }

        _ui.Visible = GameState.Mode == GameMode.Inventory;

        if (!_ui.Visible)
        {
            return;
        }

        while (_ui.TakeEvent("select"))
        {
            _selected = int.TryParse(_ui.EventArgument, NumberStyles.Integer, CultureInfo.InvariantCulture, out var index) ? index : -1;
        }

        if (_ui.WasClicked("use"))
        {
            Use();
        }

        if (_ui.WasClicked("close"))
        {
            GameState.SetMode(GameMode.Playing);
        }

        Show();
    }

    private void Use()
    {
        if (_selected < 0 || _selected >= GameState.Items.Count)
        {
            return;
        }

        var item = GameState.Items[_selected];

        switch (item.Name)
        {
            case "Potion":
                GameState.Heal(PotionHealing);
                GameState.Toast("+40 HP");
                break;
            case "Crown":
                GameState.Toast("The crown fits.");
                return;
            default:
                GameState.Toast($"The {item.Name} glows for a moment.");
                break;
        }

        if (--item.Count <= 0)
        {
            GameState.Items.RemoveAt(_selected);
            _selected = -1;
        }
    }

    private void Show()
    {
        var items = GameState.Items;
        _selected = _selected < items.Count ? _selected : -1;

        _ui!.SetListCount("items", (uint)items.Count);

        for (var index = 0; index < items.Count; ++index)
        {
            var slot = (uint)index;
            _ui.SetListString("items", slot, "name", items[index].Name);
            _ui.SetListNumber("items", slot, "count", items[index].Count);
            _ui.SetListString("items", slot, "color", items[index].Color);
        }

        _ui.SetNumber("selected", _selected);
        _ui.SetString("detail_name", _selected >= 0 ? items[_selected].Name : "");
        _ui.SetString("detail_text", _selected >= 0 ? items[_selected].Description : "Pick an item.");
    }
}
