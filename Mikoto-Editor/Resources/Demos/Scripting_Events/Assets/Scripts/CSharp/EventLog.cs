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
/// The HUD's list of what happened, newest last. Other scripts write to it; it adds the
/// application's own messages: focus, pause and quit, and scenes that load.
/// </summary>
public sealed class EventLog : Behaviour
{
    private const int LineCount = 8;

    private static EventLog? _instance;

    private readonly Queue<string> _lines = new();
    private Canvas _hud = null!;

    public static void Write(string line)
    {
        _instance?.Add(line);
    }

    private void Awake()
    {
        _instance = this;
        _hud = GetComponent<Canvas>()!;
    }

    private void OnApplicationFocus(bool hasFocus)
    {
        Add(hasFocus ? "OnApplicationFocus( true )" : "OnApplicationFocus( false ): click the game to go on");
    }

    private void OnApplicationPause(bool paused)
    {
        Add($"OnApplicationPause( {paused} )");
    }

    private void OnSceneLoaded(string path)
    {
        Add($"OnSceneLoaded( \"{path}\" )");
    }

    // The HUD goes with the game, so this one is for the Console.
    private void OnApplicationQuit()
    {
        Debug.Log("OnApplicationQuit: the place to save");
    }

    private void OnDestroy()
    {
        _instance = null;
    }

    private void Add(string line)
    {
        _lines.Enqueue(line);

        while (_lines.Count > LineCount)
        {
            _lines.Dequeue();
        }

        string[] lines = _lines.ToArray();

        for (int index = 0; index < LineCount; ++index)
        {
            _hud.SetText($"Line {index}", index < lines.Length ? lines[index] : "");
        }
    }
}
