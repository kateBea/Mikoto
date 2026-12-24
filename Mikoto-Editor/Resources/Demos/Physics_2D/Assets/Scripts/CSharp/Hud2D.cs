using Mikoto;

/// <summary>The score and the controls; R drops the crates and balls again by reloading.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class Hud2D : Behaviour
{
    public Actor? Runner;
    public Actor? Paddle;

    private Canvas _canvas = null!;
    private Runner2D? _runner;
    private Paddle2D? _paddle;

    private void Start()
    {
        Coin2D.Collected = 0;
        _canvas = GetComponent<Canvas>()!;
        _runner = Runner?.GetComponent<Runner2D>();
        _paddle = Paddle?.GetComponent<Paddle2D>();
    }

    private void Update()
    {
        _canvas.SetText("Score", $"Coins: {Coin2D.Collected}   {(_runner?.IsGrounded == true ? "on the ground" : "in the air")}   Paddle: {_paddle?.Angle ?? 0.0f:0} degrees");

        if (Input.GetKeyDown(Key.R))
        {
            SceneManager.LoadScene(SceneManager.ActiveScene, 0.3f);
        }
    }
}
