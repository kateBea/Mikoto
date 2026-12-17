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
using System.Linq;
using System.Text;

namespace Mikoto;

// Interfaces written in code: a fluent builder that writes the RML a UiDocument shows
// ( UiDocument.LoadRml ), so a menu can be made without opening a file. UiDocument.SaveRml writes
// the result to a .rml file to keep editing it as markup. The markup is RmlUi's, as in a file:
// https://mikke89.github.io/RmlUiDoc/pages/rml.html

/// <summary>Builds an RML document: style sheets and styles for the head, an optional data
/// model, and the body's elements. Build returns the text for UiDocument.LoadRml.</summary>
public sealed class UiBuilder
{
    private readonly List<string> _styleSheets = new();
    private readonly StringBuilder _styles = new();
    private UiModelBuilder? _model;
    private UiElement? _body;
    private string _title = "UI";

    /// <summary>The document's title ( RmlUi's debugger lists documents by it ).</summary>
    public UiBuilder Title(string title)
    {
        _title = title;
        return this;
    }

    /// <summary>Links a style sheet ( .rcss ), relative to the project.</summary>
    public UiBuilder StyleSheet(string path)
    {
        _styleSheets.Add(path);
        return this;
    }

    /// <summary>Adds style rules inline ( "body { font-family: Open Sans; }" ).</summary>
    public UiBuilder Style(string rules)
    {
        _styles.AppendLine(rules);
        return this;
    }

    /// <summary>Declares the document's data model: variables and lists the page binds to, set
    /// through UiDocument.SetNumber, SetString and SetList*. Elements inside Body use it once
    /// the body binds it ( UiElement.Model ).</summary>
    public UiBuilder Model(string name, Action<UiModelBuilder> declare)
    {
        _model = new UiModelBuilder(name);
        declare(_model);
        return this;
    }

    /// <summary>The page's content.</summary>
    public UiBuilder Body(Action<UiElement> build)
    {
        _body = new UiElement("body");

        if (_model != null)
        {
            _body.Attribute("data-model", _model.Name);
        }

        build(_body);
        return this;
    }

    /// <summary>The document as RML text.</summary>
    public string Build()
    {
        var rml = new StringBuilder();
        rml.Append("<rml>\n<head>\n");
        rml.Append("<title>").Append(UiElement.Escape(_title)).Append("</title>\n");

        foreach (var sheet in _styleSheets)
        {
            rml.Append("<link type=\"text/rcss\" href=\"").Append(UiElement.Escape(sheet)).Append("\"/>\n");
        }

        if (_styles.Length > 0)
        {
            rml.Append("<style>\n").Append(_styles).Append("</style>\n");
        }

        _model?.Write(rml);
        rml.Append("</head>\n");
        (_body ?? new UiElement("body")).Write(rml, 0);
        rml.Append("</rml>\n");
        return rml.ToString();
    }

    public override string ToString() => Build();
}

/// <summary>A data model's declarations ( the document's data-model block ).</summary>
public sealed class UiModelBuilder
{
    private readonly List<(string Name, string Value)> _variables = new();
    private readonly List<string> _lists = new();

    internal UiModelBuilder(string name) => Name = name;

    /// <summary>The model's name, which elements bind with data-model.</summary>
    public string Name { get; }

    /// <summary>A variable with its first value; scripts change it later.</summary>
    public UiModelBuilder Var(string name, string value = "")
    {
        _variables.Add((name, value));
        return this;
    }

    public UiModelBuilder Var(string name, double value) => Var(name, value.ToString(CultureInfo.InvariantCulture));

    public UiModelBuilder Var(string name, bool value) => Var(name, value ? "true" : "false");

    /// <summary>A list of records ( data-for="item : name" walks it ).</summary>
    public UiModelBuilder List(string name)
    {
        _lists.Add(name);
        return this;
    }

    internal void Write(StringBuilder rml)
    {
        rml.Append("<data-model name=\"").Append(UiElement.Escape(Name)).Append("\">\n");

        foreach (var (name, value) in _variables)
        {
            rml.Append("    <var name=\"").Append(UiElement.Escape(name)).Append("\" value=\"").Append(UiElement.Escape(value)).Append("\"/>\n");
        }

        foreach (var list in _lists)
        {
            rml.Append("    <list name=\"").Append(UiElement.Escape(list)).Append("\"/>\n");
        }

        rml.Append("</data-model>\n");
    }
}

/// <summary>An element being built: its attributes, then its content. Each adding method returns
/// this element, so calls chain; the ones taking an Action build the new element's content.</summary>
public sealed class UiElement
{
    private const int IndentWidth = 4;

    private readonly string _tag;
    private readonly List<(string Name, string Value)> _attributes = new();
    private readonly List<object> _content = new();// UiElement, or markup text
    private readonly bool _empty;

    internal UiElement(string tag, bool empty = false)
    {
        _tag = tag;
        _empty = empty;
    }

    /// <summary>Text with RML's special characters written as entities.</summary>
    public static string Escape(string text) =>
        text.Replace("&", "&amp;").Replace("<", "&lt;").Replace(">", "&gt;").Replace("\"", "&quot;");

    // ---------------------------------------------------------------- this element

    /// <summary>Sets an attribute ( id, class, style, data-* ).</summary>
    public UiElement Attribute(string name, string value)
    {
        _attributes.RemoveAll(attribute => attribute.Name == name);
        _attributes.Add((name, value));
        return this;
    }

    /// <summary>The id scripts find the element by ( UiDocument.SetText, WasClicked ).</summary>
    public UiElement Id(string id) => Attribute("id", id);

    /// <summary>Space-separated classes the style sheets style.</summary>
    public UiElement Class(string classes) => Attribute("class", classes);

    /// <summary>Inline style declarations ( "width: 40%; color: #ffcc00;" ).</summary>
    public UiElement Style(string declarations) => Attribute("style", declarations);

    /// <summary>Binds the element and its content to the data model ( on the body by default ).</summary>
    public UiElement Model(string name) => Attribute("data-model", name);

    /// <summary>Calls a data event when clicked ( data-event-click ), taken with UiDocument.TakeEvent.</summary>
    public UiElement OnClick(string call) => Attribute("data-event-click", call);

    /// <summary>Repeats the element per record of a list ( data-for="item : list" ).</summary>
    public UiElement For(string list, string item = "item") => Attribute("data-for", $"{item} : {list}");

    /// <summary>Shows the element only while the expression is true ( data-if ).</summary>
    public UiElement If(string expression) => Attribute("data-if", expression);

    /// <summary>Adds the class while the expression is true ( data-class-name ).</summary>
    public UiElement ClassIf(string name, string expression) => Attribute($"data-class-{name}", expression);

    // ---------------------------------------------------------------- content

    /// <summary>Plain text; {{name}} shows a data model variable.</summary>
    public UiElement Text(string text)
    {
        _content.Add(Escape(text));
        return this;
    }

    /// <summary>Markup written as it is.</summary>
    public UiElement Rml(string markup)
    {
        _content.Add(markup);
        return this;
    }

    /// <summary>A child element of any tag.</summary>
    public UiElement Add(string tag, Action<UiElement>? build = null)
    {
        var child = new UiElement(tag);
        build?.Invoke(child);
        _content.Add(child);
        return this;
    }

    /// <summary>A block container.</summary>
    public UiElement Div(Action<UiElement> build) => Add("div", build);

    /// <summary>A block container with an id and classes.</summary>
    public UiElement Div(string id, string classes, Action<UiElement> build) =>
        Add("div", child => build(Identify(child, id, classes)));

    /// <summary>A heading ( h1 to h6 ).</summary>
    public UiElement Heading(string text, int level = 1, string id = "") =>
        Add($"h{Math.Clamp(level, 1, 6)}", child => Identify(child, id, "").Text(text));

    /// <summary>A paragraph of text.</summary>
    public UiElement Paragraph(string text, string id = "", string classes = "") =>
        Add("p", child => Identify(child, id, classes).Text(text));

    /// <summary>A button with a label; WasClicked( id ) sees it pressed.</summary>
    public UiElement Button(string id, string label, string classes = "") =>
        Add("button", child => Identify(child, id, classes).Text(label));

    /// <summary>An image, relative to the project.</summary>
    public UiElement Image(string source, string id = "", string classes = "") =>
        AddEmpty("img", child => Identify(child, id, classes).Attribute("src", source));

    /// <summary>A one-line text field; GetValue( id ) reads it.</summary>
    public UiElement TextField(string id, string value = "", string placeholder = "") =>
        AddEmpty("input", child => child.Id(id).Attribute("type", "text").Attribute("value", value).Attribute("placeholder", placeholder));

    /// <summary>A slider between min and max; GetValue( id ) reads it, WasChanged( id ) sees it move.</summary>
    public UiElement Slider(string id, double min, double max, double value, double step = 0.01) =>
        AddEmpty("input", child => child.Id(id).Attribute("type", "range")
            .Attribute("min", Format(min)).Attribute("max", Format(max))
            .Attribute("step", Format(step)).Attribute("value", Format(value)));

    /// <summary>A checkbox; GetValue( id ) is "on" while checked.</summary>
    public UiElement Checkbox(string id, bool isChecked = false) =>
        AddEmpty("input", child =>
        {
            child.Id(id).Attribute("type", "checkbox").Attribute("value", "on");

            if (isChecked)
            {
                child.Attribute("checked", "");
            }
        });

    /// <summary>A drop-down list of options ( value, label ); GetValue( id ) is the chosen value.</summary>
    public UiElement Select(string id, IEnumerable<(string Value, string Label)> options, string selected = "") =>
        Add("select", child =>
        {
            child.Id(id);

            foreach (var (value, label) in options)
            {
                child.Add("option", option =>
                {
                    option.Attribute("value", value).Text(label);

                    if (value == selected)
                    {
                        option.Attribute("selected", "");
                    }
                });
            }
        });

    /// <summary>A bar filled to value between 0 and 1 ( health, loading ); SetAttribute( id, "value", ... ) moves it.</summary>
    public UiElement Progress(string id, double value, string classes = "") =>
        AddEmpty("progress", child => Identify(child, id, classes).Attribute("value", Format(value)));

    // ---------------------------------------------------------------- writing

    internal void Write(StringBuilder rml, int depth)
    {
        var indent = new string(' ', depth * IndentWidth);
        rml.Append(indent).Append('<').Append(_tag);

        foreach (var (name, value) in _attributes)
        {
            rml.Append(' ').Append(name).Append("=\"").Append(Escape(value)).Append('"');
        }

        if (_empty)
        {
            rml.Append("/>\n");
            return;
        }

        rml.Append('>');

        // Text alone stays on the element's line: <button>Play</button>.
        if (_content.All(item => item is string))
        {
            foreach (var item in _content)
            {
                rml.Append((string)item);
            }

            rml.Append("</").Append(_tag).Append(">\n");
            return;
        }

        rml.Append('\n');

        foreach (var item in _content)
        {
            if (item is UiElement element)
            {
                element.Write(rml, depth + 1);
            }
            else
            {
                rml.Append(indent).Append(' ', IndentWidth).Append((string)item).Append('\n');
            }
        }

        rml.Append(indent).Append("</").Append(_tag).Append(">\n");
    }

    private UiElement AddEmpty(string tag, Action<UiElement> build)
    {
        var child = new UiElement(tag, empty: true);
        build(child);
        _content.Add(child);
        return this;
    }

    private static UiElement Identify(UiElement element, string id, string classes)
    {
        if (id.Length > 0)
        {
            element.Id(id);
        }

        if (classes.Length > 0)
        {
            element.Class(classes);
        }

        return element;
    }

    private static string Format(double value) => value.ToString(CultureInfo.InvariantCulture);
}
