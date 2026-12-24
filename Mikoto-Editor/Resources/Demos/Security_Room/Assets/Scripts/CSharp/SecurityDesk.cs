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
/// The desk's keys. 1 to 4 put a camera on the main monitor ( <see cref="CameraCapture.Camera"/> )
/// and L changes how that monitor's picture looks. V records the game to an MP4 file in the
/// project ( <see cref="Recorder"/> ), and P plays the last recording on the playback screen, a
/// VideoPlayer like any other.
/// </summary>
public sealed class SecurityDesk : Behaviour
{
    private static readonly Key[] CameraKeys = [Key.Alpha1, Key.Alpha2, Key.Alpha3, Key.Alpha4];
    private static readonly VideoDisplayLook[] Looks = Enum.GetValues<VideoDisplayLook>();

    [Header("Controls")]
    public Key LookKey = Key.L;
    public Key RecordKey = Key.V;
    public Key PlayKey = Key.P;

    [Header("Scene")]
    public string CameraPrefix = "Camera ";
    public string MainMonitorName = "Main monitor";
    public string MainLabelName = "Main monitor / label";
    public string PlaybackName = "Playback screen";
    public string HudName = "Security HUD";

    [Header("Recording")]
    [Tooltip("Relative to the project.")]
    public string Folder = "Recordings";
    public int FrameRate = 60;
    public RecordQuality Quality = RecordQuality.High;

    private CameraCapture? _monitor;
    private Text? _label;
    private VideoPlayer? _playback;
    private Canvas? _hud;
    private string _lastClip = "";
    private int _clips;
    private int _look;

    private void Start()
    {
        _monitor = Actor.Find(MainMonitorName)?.GetComponent<CameraCapture>();
        _label = Actor.Find(MainLabelName)?.GetComponent<Text>();
        _playback = Actor.Find(PlaybackName)?.GetComponent<VideoPlayer>();
        _hud = Actor.Find(HudName)?.GetComponent<Canvas>();
        ShowCamera(0);
    }

    private void Update()
    {
        for (int index = 0; index < CameraKeys.Length; ++index)
        {
            if (Input.GetKeyDown(CameraKeys[index]))
            {
                ShowCamera(index);
            }
        }

        if (_monitor is not null && Input.GetKeyDown(LookKey))
        {
            _look = (_look + 1) % Looks.Length;
            _monitor.Look = Looks[_look];
        }

        if (Input.GetKeyDown(RecordKey))
        {
            ToggleRecording();
        }

        if (_playback is not null && Input.GetKeyDown(PlayKey) && _lastClip.Length > 0 && !Recorder.IsRecording)
        {
            _playback.Clip = _lastClip;
            _playback.Play();
        }

        _hud?.SetText("Look", $"Main monitor: {Looks[_look]}");
        _hud?.SetText("Recording", DescribeRecording());
    }

    private void ShowCamera(int index)
    {
        if (_monitor is null || Actor.Find($"{CameraPrefix}{index + 1}") is not { } camera)
        {
            return;
        }

        _monitor.Camera = camera;

        if (_label is not null)
        {
            _label.Value = $"MAIN  /  CAMERA {index + 1}";
        }
    }

    private void ToggleRecording()
    {
        if (Recorder.IsRecording)
        {
            Recorder.Stop();
            return;
        }

        // Every recording gets its own file: the playback screen may still have the last one open.
        ++_clips;
        _lastClip = $"{Folder}/Security_{DateTime.Now:yyyyMMdd_HHmmss}_{_clips}.mp4";
        Recorder.Start(_lastClip, FrameRate, Quality);

        // Without a video encoder on the GPU nothing starts, and there is no file to play.
        if (!Recorder.IsRecording)
        {
            _lastClip = "";
        }
    }

    private string DescribeRecording()
    {
        if (!Recorder.IsSupported)
        {
            return "This GPU has no video encoder: recording is off";
        }

        if (Recorder.IsRecording)
        {
            return $"REC {TimeSpan.FromSeconds(Recorder.Time):mm\\:ss}    V: stop";
        }

        return _lastClip.Length > 0 ? $"Saved {_lastClip}    P: play it    V: record again" : "V: record what you see";
    }
}
