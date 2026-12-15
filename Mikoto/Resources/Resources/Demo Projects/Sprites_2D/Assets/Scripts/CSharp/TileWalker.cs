using Mikoto;

/// <summary>A tile platformer's player without a physics engine ( Physics_2D shows the
/// Box2D way ): it walks and jumps against the Tilemap's solid cells. A/D or the arrows walk,
/// Space jumps; the sprite flips to face its way and plays "idle", "walk" or "jump".
/// E puts a crate in the cell in front, Q takes it away ( Tilemap.SetTile ).</summary>
[RequireComponent(typeof(SpriteRenderer))]
public sealed class TileWalker : Behaviour
{
    [Tooltip("The level's Tilemap.")]
    public Actor? Level;

    [Tooltip("Metres per second.")]
    public float Speed = 5.0f;

    [Tooltip("Upward speed when a jump starts, in metres per second.")]
    public float JumpSpeed = 11.0f;

    [Tooltip("Metres per second squared.")]
    public float Gravity = 30.0f;

    [Tooltip("Legend symbols that draw but do not block ( grass, bushes, signs ).")]
    public string DecorSymbols = "bgsf";

    [Tooltip("The legend symbol E places.")]
    public string CrateSymbol = "C";

    [Tooltip("Below this height the player falls back to where it started.")]
    public float FallLimit = -6.0f;

    // The body, around the sprite's bottom centre pivot: narrower than the art, so the
    // player slips past corners as players expect.
    private const float HalfWidth = 0.38f;
    private const float Height = 1.15f;
    private const float Skin = 0.01f;
    private const float MaxStep = 0.45f;

    private SpriteRenderer _sprite = null!;
    private Tilemap? _tiles;
    private Vector3 _start;
    private float _verticalSpeed;
    private bool _grounded;
    private float _facing = 1.0f;

    private void Start()
    {
        _sprite = GetComponent<SpriteRenderer>()!;
        _tiles = Level?.GetComponent<Tilemap>();
        _start = Transform.Position;
    }

    private void Update()
    {
        if (_tiles is null)
        {
            return;
        }

        float dt = MathF.Min(Time.DeltaTime, MaxStep / MathF.Max(Speed, JumpSpeed));
        float input = (Input.GetKey(Key.D) || Input.GetKey(Key.RightArrow) ? 1.0f : 0.0f) - (Input.GetKey(Key.A) || Input.GetKey(Key.LeftArrow) ? 1.0f : 0.0f);

        if (input != 0.0f)
        {
            _facing = input;
            _sprite.FlipX = input < 0.0f;
        }

        if (_grounded && Input.GetKeyDown(Key.Space))
        {
            _verticalSpeed = JumpSpeed;
            _grounded = false;
        }

        _verticalSpeed -= Gravity * dt;
        Vector3 position = Transform.Position;
        position.X = MoveHorizontally(position, input * Speed * dt);
        position.Y = MoveVertically(position, _verticalSpeed * dt);

        if (position.Y < FallLimit)
        {
            position = _start;
            _verticalSpeed = 0.0f;
        }

        Transform.Position = position;
        _sprite.Play(!_grounded ? "jump" : input != 0.0f ? "walk" : "idle");
        EditTiles(position);
    }

    private float MoveHorizontally(Vector3 position, float step)
    {
        if (step == 0.0f)
        {
            return position.X;
        }

        // The leading edge, tested at the feet, the middle and the head.
        float edge = position.X + step + MathF.Sign(step) * HalfWidth;

        for (float height = Skin; height < Height; height += Height / 2.0f - Skin)
        {
            if (IsSolid(edge, position.Y + height))
            {
                float cell = MathF.Floor(edge / _tiles!.CellSize) * _tiles.CellSize;
                return step > 0.0f ? cell - HalfWidth - Skin : cell + _tiles.CellSize + HalfWidth + Skin;
            }
        }

        return position.X + step;
    }

    private float MoveVertically(Vector3 position, float step)
    {
        float probe = step < 0.0f ? position.Y + step : position.Y + step + Height;
        bool hit = IsSolid(position.X - HalfWidth + Skin, probe) || IsSolid(position.X + HalfWidth - Skin, probe);
        _grounded = hit && step < 0.0f;

        if (!hit)
        {
            return position.Y + step;
        }

        _verticalSpeed = 0.0f;
        float cell = MathF.Floor(probe / _tiles!.CellSize) * _tiles.CellSize;
        return step < 0.0f ? cell + _tiles.CellSize : cell - Height - Skin;
    }

    private void EditTiles(Vector3 position)
    {
        Vector2 front = _tiles!.WorldToCell(new Vector3(position.X + _facing * (HalfWidth + _tiles.CellSize * 0.5f), position.Y + Skin, 0.0f));

        if (Input.GetKeyDown(Key.E) && _tiles.GetTile((int)front.X, (int)front.Y) == " ")
        {
            _tiles.SetTile((int)front.X, (int)front.Y, CrateSymbol);
        }
        else if (Input.GetKeyDown(Key.Q) && _tiles.GetTile((int)front.X, (int)front.Y) == CrateSymbol)
        {
            _tiles.SetTile((int)front.X, (int)front.Y, " ");
        }
    }

    private bool IsSolid(float x, float y)
    {
        Vector2 cell = _tiles!.WorldToCell(new Vector3(x, y, 0.0f));
        string symbol = _tiles.GetTile((int)cell.X, (int)cell.Y);
        return symbol != " " && !DecorSymbols.Contains(symbol);
    }
}
