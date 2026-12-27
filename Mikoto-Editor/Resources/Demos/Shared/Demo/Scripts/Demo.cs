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
using System.Text;
using Mikoto;

/// <summary>
/// A demo's interface: its name and keys, the place the visitor is at, controls to try, the guide ( the project's README ) and a
/// menu. It belongs on an actor with a UI document that shows Shared/Demo/Demo.rml. Other scripts add controls with AddControls,
/// in their Awake.
/// </summary>
/// <remarks>The guide shows in the interface's language where the README has a translation. H or Back opens the guide, Escape or Start the menu, Page Up and Page Down visit the stations, and F1 hides
/// everything for pictures and measurements.</remarks>
public sealed class Demo : Behaviour
{
    private static readonly string[] Pages = ["guide", "scripts", "credits"];
    private static readonly QualityPreset[] Qualities = [QualityPreset.Low, QualityPreset.Medium, QualityPreset.High, QualityPreset.Ultra];

    // What scripts added before the demo starts.
    private static readonly List<(int Order, Action<DemoPanel> Build)> Controls = [];
    private static readonly List<DemoKey> ExtraKeys = [];

    [Tooltip("Off for games with an interface of their own: they show only the guide, while Escape pauses them.")]
    public bool ShowsInterface = true;

    [Tooltip("Off where Escape belongs to the demo.")]
    public bool HasMenu = true;

    [Tooltip("Off where nothing may cover the picture at first.")]
    public bool OpensGuideOnce = true;

    private readonly DemoPanel _panel = new();
    private UiDocument _document = null!;
    private List<string> _scripts = [];
    private DemoKey[] _keys = [];

    private DemoStation? _station;
    private IDemoVisitor? _visitor;
    private bool _guideOpen;
    private bool _menuOpen;
    private bool _hidden;
    private bool _isFlying;
    private float _timeScale = 1;

    /// <summary>Adds controls to the "Try it" card. Call it in Awake; a lower order comes first.</summary>
    public static void AddControls(Action<DemoPanel> build, int order = 0) => Controls.Add((order, build));

    /// <summary>Shows a key that no control has, such as a mouse button. Call it in Awake.</summary>
    public static void AddKey(string name, string action) => ExtraKeys.Add(new DemoKey(name, action));

    private void Start()
    {
        _document = GetComponent<UiDocument>() ?? throw new InvalidOperationException("A demo needs a UI document on its actor.");

        foreach ((_, Action<DemoPanel> build) in Controls.OrderBy(controls => controls.Order))
        {
            build(_panel);
        }

        // The next scene, and the next Play, add their own.
        _keys = [.. ExtraKeys];
        Controls.Clear();
        ExtraKeys.Clear();
        _guideOpen = ShowsInterface && OpensGuideOnce && !DemoFiles.WasGuideSeen();
    }

    private void OnDestroy()
    {
        if (_menuOpen)
        {
            Time.TimeScale = _timeScale;
        }
    }

    private void Update()
    {
        if (!_document.IsLoaded)
        {
            return;
        }

        // The document is empty at first, and again after its file changed.
        if (_document.GetAttribute("frame", "filled").Length == 0)
        {
            Fill();
        }

        // Nothing covers the opening flight, and its keys only end it.
        bool isFlying = OpeningFlight.Current is { IsFlying: true };

        if (isFlying != _isFlying)
        {
            _isFlying = isFlying;
            ShowFrame();
        }

        if (_isFlying)
        {
            return;
        }

        ReadKeys();
        ReadGuide();

        if (_menuOpen)
        {
            ReadMenu();
        }

        if (ShowsInterface)
        {
            _panel.Update(_document, !_menuOpen);
            ShowKeys();
            FindStation();
        }
    }

    private void Fill()
    {
        string title = DemoFiles.ReadTitle();
        string credits = DemoFiles.WriteCredits();

        _document.SetText("name", title);
        _document.SetText("menu-name", title);
        _document.SetRml("rows", _panel.Write());
        _document.SetRml("page-scripts", DemoFiles.WriteScripts(out _scripts));
        _document.SetRml("page-credits", credits);

        _document.SetClass("title", "off", !ShowsInterface);
        _document.SetClass("place", "off", true);
        _document.SetClass("try", "off", !ShowsInterface || _panel.IsEmpty);
        _document.SetClass("tab-scripts", "off", _scripts.Count == 0);
        _document.SetClass("tab-credits", "off", credits.Length == 0);
        _document.SetClass("menu-flight", "off", OpeningFlight.Current is null);
        ShowFrame();

        _station = null;
        _visitor = null;
        ShowPage(Pages[0]);
        ShowGuide(_guideOpen);
        ShowMenu(_menuOpen);
        _document.SetAttribute("frame", "filled", "true");
    }

    private void ShowFrame() => _document.SetClass("frame", "off", _hidden || _isFlying);

    private void ReadKeys()
    {
        if (Input.GetKeyDown(Key.F1))
        {
            _hidden = !_hidden;
            ShowFrame();
        }

        if (Input.GetKeyDown(Key.Escape) || Input.GetGamepadButtonDown(GamepadButton.Start))
        {
            if (!ShowsInterface)
            {
                ShowGuide(!_guideOpen);
            }
            else if (HasMenu)
            {
                ShowMenu(!_menuOpen);
            }
        }

        if (_menuOpen || !ShowsInterface)
        {
            return;
        }

        if (Input.GetKeyDown(Key.H) || Input.GetGamepadButtonDown(GamepadButton.Back))
        {
            ShowGuide(!_guideOpen);
        }

        // The cross goes through what has the focus; the first press gives it to the first control.
        if (!_panel.IsEmpty && Input.GetGamepadButtonDown(GamepadButton.DpadUp) && !_guideOpen)
        {
            _document.Focus(_panel.FirstControl);
        }

        if (Input.GetKeyDown(Key.PageDown) || _document.WasClicked("next"))
        {
            GoToStation(1);
        }
        else if (Input.GetKeyDown(Key.PageUp) || _document.WasClicked("previous"))
        {
            GoToStation(-1);
        }
    }

    private void ReadGuide()
    {
        if (!_guideOpen)
        {
            return;
        }

        if (_document.WasClicked("guide-close"))
        {
            ShowGuide(false);
        }

        foreach (string page in Pages)
        {
            if (_document.WasClicked("tab-" + page))
            {
                ShowPage(page);
            }
        }

        // A built game has the scripts' text no more.
        for (int index = 0; Application.IsEditor && index < _scripts.Count; ++index)
        {
            if (_document.WasClicked($"script{index}"))
            {
                DemoFiles.Open(_scripts[index]);
            }
        }
    }

    private void ReadMenu()
    {
        if (_document.WasClicked("menu-continue"))
        {
            ShowMenu(false);
        }
        else if (_document.WasClicked("menu-guide"))
        {
            ShowMenu(false);
            ShowGuide(true);
        }
        else if (_document.WasClicked("menu-flight"))
        {
            ShowMenu(false);
            OpeningFlight.Current?.Fly();
        }
        else if (_document.WasClicked("menu-restart"))
        {
            ShowMenu(false);
            SceneManager.LoadScene(SceneManager.ActiveScene);
        }
        else if (_document.WasClicked("menu-leave"))
        {
            ShowMenu(false);
            Application.Quit();
        }

        foreach (QualityPreset quality in Qualities)
        {
            if (_document.WasClicked("quality-" + quality))
            {
                GameSettings.QualityPreset = quality;
                ShowQuality();
            }
        }
    }

    private void ShowGuide(bool open)
    {
        if (_guideOpen && !open)
        {
            DemoFiles.RememberGuide();
        }

        _guideOpen = open;
        _document.SetClass("guide", "off", !open);
        _document.SetClass("place", "beside", open);

        if (open)
        {
            _document.Focus("guide-close");
            ScrollToStation();
        }
    }

    private void ShowPage(string shown)
    {
        foreach (string page in Pages)
        {
            _document.SetClass("tab-" + page, "selected", page == shown);
            _document.SetClass("page-" + page, "off", page != shown);
        }
    }

    // The menu stops the time, and gives back the one the demo had.
    private void ShowMenu(bool open)
    {
        if (open != _menuOpen)
        {
            if (open)
            {
                _timeScale = Time.TimeScale;
            }

            Time.TimeScale = open ? 0 : _timeScale;
        }

        _menuOpen = open;
        _document.SetClass("menu", "off", !open);

        if (open)
        {
            ShowQuality();
            _document.Focus("menu-continue");
        }
    }

    private void ShowQuality()
    {
        foreach (QualityPreset quality in Qualities)
        {
            _document.SetClass("quality-" + quality, "selected", GameSettings.QualityPreset == quality);
        }
    }

    private void ShowKeys()
    {
        if (ReferenceEquals(_visitor, DemoVisitor.Current) && _document.HasElement("keys-guide"))
        {
            return;
        }

        _visitor = DemoVisitor.Current;
        StringBuilder rml = new();

        foreach (DemoKey key in (_visitor?.Keys ?? []).Concat(_keys))
        {
            rml.Append($"<span class=\"hint\">{DemoPanel.WriteKey(key.Name)} {DemoPanel.Escape(key.Action)}</span> ");
        }

        rml.Append($"<span id=\"keys-guide\" class=\"hint\">{DemoPanel.WriteKey("H")} Guide</span> <span class=\"hint\">{DemoPanel.WriteKey("F1")} Hide all</span>");
        _document.SetRml("keys", rml.ToString());
    }

    private void FindStation()
    {
        DemoStation? station = _visitor is null ? null : DemoStation.Find(_visitor.Position);

        // Between two stations the last one stays: its text is still what was just seen.
        if (station is null || ReferenceEquals(station, _station))
        {
            return;
        }

        _station = station;
        _document.SetClass("place", "off", false);
        _document.SetText("place-name", DemoFiles.TranslateHeading(station.Heading));
        _document.SetText("place-number", $"{IndexOf(station) + 1} of {DemoStation.All.Count}");
        ScrollToStation();
    }

    private void ScrollToStation()
    {
        if (_guideOpen && _station is not null)
        {
            _document.ScrollTo(DemoFiles.GetHeadingId(DemoFiles.TranslateHeading(_station.Heading)));
        }
    }

    private void GoToStation(int step)
    {
        int count = DemoStation.All.Count;

        if (count == 0 || _visitor is null)
        {
            return;
        }

        // From outside of all, the first one comes next, and the last one before.
        int index = _station is null ? (step > 0 ? 0 : count - 1) : (IndexOf(_station) + step + count) % count;
        DemoStation.All[index].Visit(_visitor);
    }

    private static int IndexOf(DemoStation station)
    {
        for (int index = 0; index < DemoStation.All.Count; ++index)
        {
            if (ReferenceEquals(DemoStation.All[index], station))
            {
                return index;
            }
        }

        return -1;
    }
}
