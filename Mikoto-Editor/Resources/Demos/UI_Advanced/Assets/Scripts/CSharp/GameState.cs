using System.Collections.Generic;
using Mikoto;

/// <summary>What the game's screens are showing: one at a time takes the player's input.</summary>
public enum GameMode
{
    Title,
    Playing,
    Inventory,
    Dialogue,
    Paused,
}

/// <summary>An inventory item: what it is, how many, and its colour in the slots.</summary>
public sealed class Item
{
    public Item(string name, string description, string color, int count = 1)
    {
        Name = name;
        Description = description;
        Color = color;
        Count = count;
    }

    public string Name { get; }
    public string Description { get; }
    public string Color { get; }
    public int Count { get; set; }
}

/// <summary>The game's state, shared by its UI behaviours ( one per document ). Each reads it
/// every frame and shows it; they change it through these members.</summary>
public static class GameState
{
    public const float MaxHealth = 100.0f;

    // Notifications stay this long on the HUD.
    public const float ToastSeconds = 3.0f;

    public static GameMode Mode { get; private set; } = GameMode.Title;
    public static float Health { get; private set; } = MaxHealth;
    public static int Crystals { get; set; }
    public static int Coins { get; set; }
    public static List<Item> Items { get; } = new();

    /// <summary>Notifications not yet expired: text and the time they go.</summary>
    public static List<(string Text, double Until)> Toasts { get; } = new();

    /// <summary>The player's behaviour, stopped while a screen takes the input.</summary>
    public static Behaviour? Player { get; set; }

    /// <summary>Changes the screen: gameplay runs only while Playing; menus stop time.</summary>
    public static void SetMode(GameMode mode)
    {
        Mode = mode;
        Time.TimeScale = mode is GameMode.Title or GameMode.Paused ? 0.0f : 1.0f;

        if (Player != null)
        {
            Player.Enabled = mode == GameMode.Playing;
        }
    }

    public static void Toast(string text) => Toasts.Add((text, Time.UnscaledElapsed + ToastSeconds));

    public static void Damage(float amount) => Health = Mathf.Clamp(Health - amount, 0.0f, MaxHealth);

    public static void Heal(float amount) => Health = Mathf.Clamp(Health + amount, 0.0f, MaxHealth);

    public static void AddItem(Item item)
    {
        var existing = Items.Find(other => other.Name == item.Name);

        if (existing != null)
        {
            existing.Count += item.Count;
        }
        else
        {
            Items.Add(item);
        }
    }

    /// <summary>Back to a new game ( Play starts the statics afresh only when the scripts reload ).</summary>
    public static void Reset()
    {
        Health = MaxHealth;
        Crystals = 0;
        Coins = 0;
        Items.Clear();
        Toasts.Clear();
        AddItem(new Item("Potion", "Restores 40 HP.", "#e0563b", 2));
    }
}
