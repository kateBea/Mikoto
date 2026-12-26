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


namespace Mikoto;

/// <summary>A file of the project that a field or a script refers to by path ( Unity's asset references ).</summary>
/// <remarks>
/// Paths are relative to the project, as the Inspector saves them. Fields of these types are
/// filled by dropping a file from the Content Browser. Two references to the same file compare equal.
/// </remarks>
public abstract class Asset : IEquatable<Asset>
{
    private protected Asset(string path)
    {
        Path = path;
    }

    /// <summary>The file, relative to the project.</summary>
    public string Path { get; }

    /// <summary>The file name without its extension.</summary>
    public string Name => System.IO.Path.GetFileNameWithoutExtension(Path);

    public bool Equals(Asset? other) => other is not null && other.GetType() == GetType() && other.Path == Path;

    public override bool Equals(object? value) => value is Asset other && Equals(other);

    public override int GetHashCode() => HashCode.Combine(GetType(), Path);

    public override string ToString() => Path;

    // The kinds the editor knows ( BehaviourAssetKind in BehaviourSchema.hh ), by class. A shader is not only a file: each
    // field gets one with parameters of its own.
    private static readonly Dictionary<Type, (string Kind, Func<string, object> Create)> Kinds = new()
    {
        [typeof(Texture)] = ("Texture", path => new Texture(path)),
        [typeof(Material)] = ("Material", path => new Material(path)),
        [typeof(Model)] = ("Model", path => new Model(path)),
        [typeof(Prefab)] = ("Prefab", path => new Prefab(path)),
        [typeof(SceneAsset)] = ("Scene", path => new SceneAsset(path)),
        [typeof(AudioClip)] = ("AudioClip", path => new AudioClip(path)),
        [typeof(VideoClip)] = ("Video", path => new VideoClip(path)),
        [typeof(ComputeShader)] = ("Shader", ComputeShader.Load),
        [typeof(ShaderMaterial)] = ("Shader", ShaderMaterial.Load),
    };

    internal static string? GetKind(Type type) => Kinds.TryGetValue(type, out var entry) ? entry.Kind : null;

    internal static object? Create(Type type, string path) =>
        string.IsNullOrEmpty(path) || !Kinds.TryGetValue(type, out var entry) ? null : entry.Create(path);
}

/// <summary>An image file.</summary>
public sealed class Texture(string path) : Asset(path);

/// <summary>A material file.</summary>
public sealed class Material(string path) : Asset(path);

/// <summary>A model file.</summary>
public sealed class Model(string path) : Asset(path);

/// <summary>A prefab file: an actor hierarchy that Actor.Instantiate copies into the scene.</summary>
public sealed class Prefab(string path) : Asset(path);

/// <summary>A scene file.</summary>
public sealed class SceneAsset(string path) : Asset(path);

/// <summary>A sound file, played by AudioSource.PlayClip.</summary>
public sealed class AudioClip(string path) : Asset(path);

/// <summary>A video file.</summary>
public sealed class VideoClip(string path) : Asset(path);

public sealed partial class Actor
{
    /// <summary>A new copy of the prefab, placed at position and rotation ( world space ) under parent.</summary>
    public static Actor? Instantiate(Prefab prefab, Vector3 position, Quaternion rotation, Transform? parent = null) =>
        InstantiatePrefab(prefab.Path, position, rotation, parent);
}

public sealed partial class AudioSource
{
    /// <summary>Plays the clip from its start.</summary>
    public void PlayClip(AudioClip clip) => PlayClip(clip.Path);
}
