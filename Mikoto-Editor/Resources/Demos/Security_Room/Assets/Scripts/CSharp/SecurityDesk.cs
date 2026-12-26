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
/// The desk: puts a camera on the main monitor ( <see cref="CameraCapture.Camera"/> ), changes how that monitor's picture looks,
/// records the game to an MP4 file in the project ( <see cref="Recorder"/> ), and plays the last recording on the playback
/// screen, a VideoPlayer like any other.
/// </summary>
public sealed class SecurityDesk : Behaviour
{
    private static readonly string[] Cameras = ["Gate", "Container lane", "Yard", "Control room"];

    [Header("Scene")]
    public string CameraPrefix = "Camera ";
    public string MainMonitorName = "Main monitor";
    public string MainLabelName = "Main monitor / label";
    public string PlaybackName = "Playback screen";

    [Header("Recording")]
    [Tooltip("Relative to the project.")]
    public string Folder = "Recordings";
    public int FrameRate = 60;
    public RecordQuality Quality = RecordQuality.High;

    private CameraCapture? _monitor;
    private Text? _label;
    private VideoPlayer? _playback;
    private string _lastClip = "";
    private int _clips;
    private int _camera;

    private void Awake() => Demo.AddControls(panel =>
    {
        panel.Choice("Main monitor", Cameras, () => _camera, ShowCamera, Key.Alpha1);
        panel.Choice("Its look", () => _monitor?.Look ?? default, look => SetLook(look));
        panel.Switch("Record", () => Recorder.IsRecording, _ => ToggleRecording(), Key.V);
        panel.Button("Play the recording", PlayRecording, Key.P);
        panel.Readout("Recording", DescribeRecording);
    });

    private void Start()
    {
        _monitor = Actor.Find(MainMonitorName)?.GetComponent<CameraCapture>();
        _label = Actor.Find(MainLabelName)?.GetComponent<Text>();
        _playback = Actor.Find(PlaybackName)?.GetComponent<VideoPlayer>();
        ShowCamera(0);
    }

    private void SetLook(VideoDisplayLook look)
    {
        if (_monitor is not null)
        {
            _monitor.Look = look;
        }
    }

    private void PlayRecording()
    {
        if (_playback is not null && _lastClip.Length > 0 && !Recorder.IsRecording)
        {
            _playback.Clip = _lastClip;
            _playback.Play();
        }
    }

    private void ShowCamera(int index)
    {
        if (_monitor is null || Actor.Find($"{CameraPrefix}{index + 1}") is not { } camera)
        {
            return;
        }

        _camera = index;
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
            return "off, this graphics card has no video encoder";
        }

        if (Recorder.IsRecording)
        {
            return $"REC {TimeSpan.FromSeconds(Recorder.Time):mm\\:ss}";
        }

        return _lastClip.Length > 0 ? $"saved as {_lastClip}" : "none yet";
    }
}
