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
using System.Globalization;
using System.Text;
using Mikoto;

/// <summary>
/// The "Try it" card: a demo adds its choices, sliders, switches and buttons once, each with a way to read and to set its value.
/// The card reads the values while it shows, so it is right when something else changes them.
/// </summary>
public sealed class DemoPanel
{
    private const float ReadoutSeconds = 0.2f;

    private readonly List<Row> _rows = [];
    private float _sinceReadout = ReadoutSeconds;

    public bool IsEmpty => _rows.Count == 0;

    /// <summary>One of several. The keys from firstKey on choose them, too: Alpha1 gives 1, 2, 3.</summary>
    public void Choice(string label, string[] options, Func<int> get, Action<int> set, Key? firstKey = null) =>
        _rows.Add(new ChoiceRow(NextId(), label, options, get, set, firstKey));

    /// <summary>One of an enum's values, by their names.</summary>
    public void Choice<T>(string label, Func<T> get, Action<T> set, Key? firstKey = null, params T[] values) where T : struct, Enum
    {
        T[] shown = values.Length > 0 ? values : Enum.GetValues<T>();
        string[] names = Array.ConvertAll(shown, value => Spaced(value.ToString()));
        Choice(label, names, () => Array.IndexOf(shown, get()), index => set(shown[index]), firstKey);
    }

    public void Slider(string label, float minimum, float maximum, string unit, Func<float> get, Action<float> set, float step = 0) =>
        _rows.Add(new SliderRow(NextId(), label, minimum, maximum, step > 0 ? step : (maximum - minimum) / 100, unit, get, set));

    public void Switch(string label, Func<bool> get, Action<bool> set, Key? key = null) => _rows.Add(new SwitchRow(NextId(), label, get, set, key));

    public void Button(string label, Action press, Key? key = null) => _rows.Add(new ButtonRow(NextId(), label, press, key));

    /// <summary>A value to watch, a few times a second. It may have several lines.</summary>
    public void Readout(string label, Func<string> read) => _rows.Add(new ReadoutRow(NextId(), label, read));

    internal string FirstControl => _rows.Find(row => row is not ReadoutRow)?.FocusId ?? "";

    internal string Write()
    {
        StringBuilder rml = new();

        foreach (Row row in _rows)
        {
            row.Write(rml);
        }

        return rml.ToString();
    }

    /// <summary>Takes what the player did, and shows what changed.</summary>
    internal void Update(UiDocument document, bool keys)
    {
        _sinceReadout += Time.UnscaledDeltaTime;
        bool readout = _sinceReadout >= ReadoutSeconds;

        if (readout)
        {
            _sinceReadout = 0;
        }

        foreach (Row row in _rows)
        {
            if (row is not ReadoutRow || readout)
            {
                row.Update(document, keys);
            }
        }
    }

    internal static string Escape(string text) => text.Replace("&", "&amp;").Replace("<", "&lt;").Replace(">", "&gt;").Replace("{", "&#123;").Replace("}", "&#125;");

    internal static string WriteKey(string name) => $"<span class=\"key\">{Escape(name)}</span>";

    private string NextId() => $"row{_rows.Count}";

    // "ClusterLevels" as "Cluster levels".
    private static string Spaced(string name)
    {
        StringBuilder text = new();

        foreach (char letter in name)
        {
            bool starts = text.Length > 0 && char.IsUpper(letter) && !char.IsUpper(text[^1]);
            text.Append(starts ? " " + char.ToLowerInvariant(letter) : letter.ToString());
        }

        return text.ToString();
    }

    private static Key Next(Key first, int index) => (Key)((int)first + index);

    private static string NameOf(Key key) => key.ToString().Replace("Alpha", "");

    private abstract class Row(string id, string label)
    {
        protected string Id { get; } = id;

        protected string Label { get; } = label;

        internal virtual string FocusId => Id;

        internal abstract void Write(StringBuilder rml);

        internal abstract void Update(UiDocument document, bool keys);

        protected void WriteLabel(StringBuilder rml, Key? key = null)
        {
            string shown = key is null ? "" : " " + WriteKey(NameOf(key.Value));
            rml.Append($"<div class=\"row\"><span class=\"label\">{Escape(Label)}{shown}</span>");
        }
    }

    private sealed class ChoiceRow(string id, string label, string[] options, Func<int> get, Action<int> set, Key? firstKey) : Row(id, label)
    {
        private int _shown = -1;

        internal override string FocusId => OptionId(0);

        internal override void Write(StringBuilder rml)
        {
            _shown = -1;
            WriteLabel(rml);
            rml.Append("<div class=\"choice\">");

            for (int index = 0; index < options.Length; ++index)
            {
                string key = firstKey is null ? "" : WriteKey(NameOf(Next(firstKey.Value, index))) + " ";
                rml.Append($"<button id=\"{OptionId(index)}\" class=\"option\">{key}{Escape(options[index])}</button>");
            }

            rml.Append("</div></div>");
        }

        internal override void Update(UiDocument document, bool keys)
        {
            for (int index = 0; index < options.Length; ++index)
            {
                if (document.WasClicked(OptionId(index)) || (keys && firstKey is not null && Input.GetKeyDown(Next(firstKey.Value, index))))
                {
                    set(index);
                }
            }

            int chosen = get();

            if (chosen == _shown)
            {
                return;
            }

            if (_shown >= 0)
            {
                document.SetClass(OptionId(_shown), "selected", false);
            }

            if (chosen >= 0 && chosen < options.Length)
            {
                document.SetClass(OptionId(chosen), "selected", true);
            }

            _shown = chosen;
        }

        private string OptionId(int index) => $"{Id}-{index}";
    }

    private sealed class SliderRow(string id, string label, float minimum, float maximum, float step, string unit, Func<float> get, Action<float> set) : Row(id, label)
    {
        private float _shown = float.NaN;

        internal override void Write(StringBuilder rml)
        {
            _shown = float.NaN;
            WriteLabel(rml);
            rml.Append(CultureInfo.InvariantCulture, $"<div class=\"slide\"><input id=\"{Id}\" type=\"range\" min=\"{minimum}\" max=\"{maximum}\" step=\"{step}\" value=\"{get()}\"/>");
            rml.Append($"<span id=\"{Id}-value\" class=\"value\"></span></div></div>");
        }

        internal override void Update(UiDocument document, bool keys)
        {
            // Setting the slider from here reports a change as well: only one that differs came from the player.
            if (document.WasChanged(Id) && float.TryParse(document.GetValue(Id), CultureInfo.InvariantCulture, out float moved) && MathF.Abs(moved - _shown) > step / 2)
            {
                set(moved);
                Show(document, moved);
                return;
            }

            float value = get();

            if (float.IsNaN(_shown) || MathF.Abs(value - _shown) > step / 2)
            {
                document.SetValue(Id, value.ToString(CultureInfo.InvariantCulture));
                Show(document, value);
            }
        }

        private void Show(UiDocument document, float value)
        {
            _shown = value;
            string format = step >= 1 ? "0" : step >= 0.1f ? "0.0" : "0.00";
            document.SetText(Id + "-value", (value.ToString(format, CultureInfo.InvariantCulture) + " " + unit).TrimEnd());
        }
    }

    private sealed class SwitchRow(string id, string label, Func<bool> get, Action<bool> set, Key? key) : Row(id, label)
    {
        private bool? _shown;

        internal override void Write(StringBuilder rml)
        {
            _shown = null;
            WriteLabel(rml, key);
            rml.Append($"<button id=\"{Id}\" class=\"switch\"><div class=\"knob\"></div></button></div>");
        }

        internal override void Update(UiDocument document, bool keys)
        {
            if (document.WasClicked(Id) || (keys && key is not null && Input.GetKeyDown(key.Value)))
            {
                set(!get());
            }

            bool on = get();

            if (on != _shown)
            {
                document.SetClass(Id, "on", on);
                _shown = on;
            }
        }
    }

    private sealed class ButtonRow(string id, string label, Action press, Key? key) : Row(id, label)
    {
        internal override void Write(StringBuilder rml)
        {
            string shown = key is null ? "" : WriteKey(NameOf(key.Value)) + " ";
            rml.Append($"<div class=\"row\"><button id=\"{Id}\" class=\"wide\">{shown}{Escape(Label)}</button></div>");
        }

        internal override void Update(UiDocument document, bool keys)
        {
            if (document.WasClicked(Id) || (keys && key is not null && Input.GetKeyDown(key.Value)))
            {
                press();
            }
        }
    }

    private sealed class ReadoutRow(string id, string label, Func<string> read) : Row(id, label)
    {
        internal override void Write(StringBuilder rml)
        {
            WriteLabel(rml);
            rml.Append($"<span id=\"{Id}\" class=\"readout\"></span></div>");
        }

        internal override void Update(UiDocument document, bool keys) => document.SetRml(Id, Escape(read()).Replace("\n", "<br/>"));
    }
}
