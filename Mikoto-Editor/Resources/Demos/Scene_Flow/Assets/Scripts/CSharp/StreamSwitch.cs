using Mikoto;

/// <summary>Streams a sub-scene in and out ( Unreal's level streaming ): stepping on the pad
/// loads it under the level, stepping on it again unloads it.</summary>
public sealed class StreamSwitch : Behaviour
{
    public string SubScene = "Scene/Bonus_Room.mktscn";

    private Renderer? _renderer;

    private void Start() => _renderer = GetComponent<Renderer>();

    private void Update()
    {
        if (_renderer is not null)
        {
            _renderer.EmissionColor = SceneManager.IsSceneLoaded(SubScene) ? new Color(0.2f, 0.9f, 0.4f) : new Color(0.6f, 0.4f, 0.05f);
        }
    }

    private void OnTriggerEnter(Collider other)
    {
        if (!other.Actor.Name.StartsWith("Player", StringComparison.Ordinal) || SceneManager.IsLoading)
        {
            return;
        }

        if (SceneManager.IsSceneLoaded(SubScene))
        {
            SceneManager.UnloadScene(SubScene);
        }
        else
        {
            SceneManager.LoadSceneAdditive(SubScene);
        }
    }
}
