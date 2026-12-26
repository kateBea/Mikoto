using Mikoto;

/// <summary>The score for the interface; R drops the crates and balls again by reloading the scene.</summary>
public sealed class Hud2D : Behaviour
{
    public Actor? Runner;
    public Actor? Paddle;

    private Runner2D? _runner;
    private Paddle2D? _paddle;

    private void Awake()
    {
        Demo.AddControls(panel =>
        {
            panel.Readout("Coins", () => Coin2D.Collected.ToString());
            panel.Readout("Runner", () => _runner?.IsGrounded == true ? "on the ground" : "in the air");
            panel.Readout("Paddle", () => $"{_paddle?.Angle ?? 0.0f:0} degrees");
        });
        Demo.AddKey("A D", "Run");
        Demo.AddKey("Space", "Jump");
        Demo.AddKey("E", "Turn the paddle the other way");
        Demo.AddKey("R", "Start again");
    }

    private void Start()
    {
        Coin2D.Collected = 0;
        _runner = Runner?.GetComponent<Runner2D>();
        _paddle = Paddle?.GetComponent<Paddle2D>();
    }

    private void Update()
    {
        if (Input.GetKeyDown(Key.R))
        {
            SceneManager.LoadScene(SceneManager.ActiveScene, 0.3f);
        }
    }
}
