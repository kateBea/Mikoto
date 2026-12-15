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


using Mikoto.Hosting;

namespace Mikoto;

/// <summary>
/// Data shared by the behaviours that reference it ( Unity's ScriptableObject ): a class
/// deriving from ScriptableAsset, saved as a .mktasset file whose fields are edited in the
/// editor. Mark the class with CreateAssetMenu to create files from the Content Browser.
/// </summary>
/// <remarks>
/// A file is loaded once per Play session: every field and Load call that names it gets the
/// same instance. Fields follow the behaviours' rules ( public, or SerializeField ).
/// </remarks>
public abstract class ScriptableAsset
{
    /// <summary>The file this asset was loaded from, relative to the project.</summary>
    public string Path { get; internal set; } = "";

    /// <summary>The file name without its extension.</summary>
    public string Name => System.IO.Path.GetFileNameWithoutExtension(Path);

    /// <summary>Runs once the asset is loaded and its fields are set.</summary>
    protected virtual void OnEnable()
    {
    }

    internal void Enable() => OnEnable();

    /// <summary>The asset saved at path ( relative to the project ), or null when it is missing or of another class.</summary>
    public static T? Load<T>(string path) where T : ScriptableAsset =>
        BehaviourHost.LoadAsset(CoroutineScheduler.CurrentWorld, path) as T;
}
