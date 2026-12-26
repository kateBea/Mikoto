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
    private const int LongestLicense = 4000;

    private static readonly string[] ScriptExtensions = [".cs", ".lua", ".luau", ".cpp", ".hh"];
    private static readonly string[] LicenseNames = ["license", "attribution", "credits", "notice"];

    // Folders of builds and caches.
    private static readonly string[] SkippedFolders = ["bin", "obj"];

    // One line for each guide that was closed once.
    private static string MemoryFile => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Mikoto", "SeenGuides.txt");

    private static string FolderName => Path.GetFileName(Path.TrimEndingDirectorySeparator(Path.GetFullPath(Application.ProjectPath)));

    /// <summary>The README's first heading, or the folder's name.</summary>
    internal static string ReadTitle()
    {
        string readme = Path.Combine(Application.ProjectPath, Readme);
        string? heading = File.Exists(readme) ? File.ReadLines(readme).FirstOrDefault(line => line.StartsWith("# ", StringComparison.Ordinal)) : null;
        return heading?[2..].Trim() ?? FolderName.Replace('_', ' ');
    }

    internal static bool WasGuideSeen() => File.Exists(MemoryFile) && File.ReadLines(MemoryFile).Contains(FolderName);

    internal static void RememberGuide()
    {
        if (WasGuideSeen())
        {
            return;
        }

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(MemoryFile)!);
            File.AppendAllText(MemoryFile, FolderName + Environment.NewLine);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // Then the guide opens again next time.
            Mikoto.Debug.LogWarning($"The demo can't remember its guide: {error.Message}");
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

    /// <summary>The id a heading has in the guide: letters and digits in lower case, dashes between words.</summary>
    internal static string GetHeadingId(string heading) => NoWord().Replace(heading.ToLowerInvariant(), "-").Trim('-');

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

    [GeneratedRegex(@"[^\p{L}\p{N}]+")]
    private static partial Regex NoWord();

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
