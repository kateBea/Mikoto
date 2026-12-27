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
using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;
using Mikoto;

/// <summary>What the interface reads from the demo's folder: its title, its scripts and its licenses.</summary>
internal static partial class DemoFiles
{
    private const string Readme = "README.md";
    private const string FlightMark = "/flight";
    private const char LastAscii = '\x7F';
    private const int LongestLicense = 4000;

    private static readonly string[] ScriptExtensions = [".cs", ".lua", ".luau", ".cpp", ".hh"];
    private static readonly string[] LicenseNames = ["license", "attribution", "credits", "notice"];

    // Folders of builds and caches.
    private static readonly string[] SkippedFolders = ["bin", "obj"];

    // One line for each guide that was closed once.
    private static string MemoryFile => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Mikoto", "SeenGuides.txt");

    private static string FolderName => Path.GetFileName(Path.TrimEndingDirectorySeparator(Path.GetFullPath(Application.ProjectPath)));

    private static string ReadmeFile => Path.Combine(Application.ProjectPath, Readme);

    /// <summary>The README in the interface's language; it lies beside the English one, such as README.es.md.</summary>
    private static string TranslationFile => Path.ChangeExtension(ReadmeFile, $".{Application.Language}.md");

    /// <summary>The first heading of the guide that shows, or the folder's name.</summary>
    internal static string ReadTitle()
    {
        string shown = File.Exists(TranslationFile) ? TranslationFile : ReadmeFile;
        return ReadHeadings(shown).FirstOrDefault() ?? FolderName.Replace('_', ' ');
    }

    /// <summary>A heading of the English guide as the shown one has it: both have the same headings in the same order.</summary>
    internal static string TranslateHeading(string heading)
    {
        if (!File.Exists(TranslationFile))
        {
            return heading;
        }

        int index = ReadHeadings(ReadmeFile).IndexOf(heading);
        List<string> translated = ReadHeadings(TranslationFile);
        return index >= 0 && index < translated.Count ? translated[index] : heading;
    }

    internal static bool WasGuideSeen() => IsRemembered(FolderName);

    internal static bool WasFlightSeen() => IsRemembered(FolderName + FlightMark);

    internal static void RememberGuide() => Remember(FolderName);

    internal static void RememberFlight() => Remember(FolderName + FlightMark);

    private static bool IsRemembered(string mark) => File.Exists(MemoryFile) && File.ReadLines(MemoryFile).Contains(mark);

    private static void Remember(string mark)
    {
        if (IsRemembered(mark))
        {
            return;
        }

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(MemoryFile)!);
            File.AppendAllText(MemoryFile, mark + Environment.NewLine);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // Then it shows again next time.
            Mikoto.Debug.LogWarning($"The demo can't remember what was seen: {error.Message}");
        }
    }

    /// <summary>The scripts, each with the first sentence it says about itself.</summary>
    internal static string WriteScripts(out List<string> files)
    {
        files = [.. Enumerate().Where(path => ScriptExtensions.Contains(Path.GetExtension(path)))];
        StringBuilder rml = new();

        for (int index = 0; index < files.Count; ++index)
        {
            rml.Append($"<div id=\"script{index}\" class=\"file\"><strong>{DemoPanel.Escape(Path.GetFileName(files[index]))}</strong>");
            rml.Append($"<p>{DemoPanel.Escape(ReadSummary(files[index]))}</p></div>");
        }

        return rml.ToString();
    }

    /// <summary>The license files; empty when the demo has none.</summary>
    internal static string WriteCredits()
    {
        StringBuilder rml = new();

        foreach (string path in Enumerate().Where(path => LicenseNames.Any(name => Path.GetFileName(path).Contains(name, StringComparison.OrdinalIgnoreCase))))
        {
            string text = File.ReadAllText(path);
            text = text.Length > LongestLicense ? text[..LongestLicense] + "…" : text;
            rml.Append($"<h3>{DemoPanel.Escape(Path.GetRelativePath(Application.ProjectPath, path).Replace('\\', '/'))}</h3><pre>{DemoPanel.Escape(text)}</pre>");
        }

        return rml.ToString();
    }

    /// <summary>Opens a file with the program that the system has for it.</summary>
    internal static void Open(string path) => Process.Start(new ProcessStartInfo(path) { UseShellExecute = true });

    /// <summary>The id a heading has in the guide: letters and digits in lower case, dashes between words. Letters of other
    /// alphabets stay as they are.</summary>
    internal static string GetHeadingId(string heading)
    {
        StringBuilder id = new();

        foreach (char letter in heading)
        {
            if (letter > LastAscii)
            {
                id.Append(letter);
            }
            else if (char.IsAsciiLetterOrDigit(letter))
            {
                id.Append(char.ToLowerInvariant(letter));
            }
            else if (id.Length > 0 && id[^1] != '-')
            {
                id.Append('-');
            }
        }

        return id.ToString().TrimEnd('-');
    }

    // Without what stands in code, where a # begins a comment.
    private static List<string> ReadHeadings(string path)
    {
        List<string> headings = [];
        bool isCode = false;

        foreach (string line in File.Exists(path) ? File.ReadLines(path) : [])
        {
            if (line.StartsWith("```", StringComparison.Ordinal))
            {
                isCode = !isCode;
            }
            else if (!isCode && line.StartsWith('#') && line.TrimStart('#').StartsWith(' '))
            {
                headings.Add(line.TrimStart('#').Trim());
            }
        }

        return headings;
    }

    private static IEnumerable<string> Enumerate() => Enumerate(Application.ProjectPath).Order(StringComparer.OrdinalIgnoreCase);

    private static IEnumerable<string> Enumerate(string folder)
    {
        foreach (string file in Directory.EnumerateFiles(folder))
        {
            yield return file;
        }

        foreach (string child in Directory.EnumerateDirectories(folder))
        {
            string name = Path.GetFileName(child);

            if (name.StartsWith('.') || SkippedFolders.Contains(name))
            {
                continue;
            }

            foreach (string file in Enumerate(child))
            {
                yield return file;
            }
        }
    }

    // The first sentence of the first comment after the license.
    private static string ReadSummary(string path)
    {
        string text = File.ReadAllText(path);
        Match summary = Summary().Match(text);
        string comment = summary.Success ? summary.Groups[1].Value : string.Join(' ', Comment().Matches(text).Select(match => match.Groups[1].Value).SkipWhile(IsLicense));
        comment = Markup().Replace(comment, match => match.Groups[1].Value);
        comment = Space().Replace(comment.Replace("///", " "), " ").Trim();
        int end = comment.IndexOf(". ", StringComparison.Ordinal);
        return end < 0 ? comment : comment[..(end + 1)];
    }

    // Its lines, up to the last one: "limitations under the License."
    private static bool IsLicense(string line) => line.Contains("icense") || line.Contains("Copyright") || line.Contains("WARRANTIES") || line.Contains("agreed to in writing") || line.Trim().Length == 0;


    [GeneratedRegex(@"<summary>(.*?)</summary>", RegexOptions.Singleline)]
    private static partial Regex Summary();

    [GeneratedRegex(@"^\s*(?://+|--+|\*|/\*+)[ \t]?(.*?)(?:\*/)?\s*$", RegexOptions.Multiline)]
    private static partial Regex Comment();

    // <see cref="Water.BlendTo"/> as its name, other tags as nothing.
    [GeneratedRegex(@"<(?:see cref=""([^""]*)""\s*/|[^>]*)>")]
    private static partial Regex Markup();

    [GeneratedRegex(@"\s+")]
    private static partial Regex Space();
}
