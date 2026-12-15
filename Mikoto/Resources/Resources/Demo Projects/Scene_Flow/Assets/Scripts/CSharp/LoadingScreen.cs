using Mikoto;

/// <summary>The loading scene: shown while the next level reads, with LoadingProgress.</summary>
[RequireComponent(typeof(Canvas))]
public sealed class LoadingScreen : Behaviour
{
    public string SpinnerName = "Spinner";

    private Canvas _canvas = null!;
    private Transform? _spinner;

    private void Start()
    {
        _canvas = GetComponent<Canvas>()!;
        _spinner = Actor.Find(SpinnerName)?.Transform;
    }

    private void Update()
    {
        _canvas.SetText("Progress", $"Loading {SceneManager.LoadingProgress * 100.0f:0} %");
        _spinner?.Rotate(new Vector3(0.0f, 180.0f * Time.UnscaledDeltaTime, 0.0f));
    }
}
