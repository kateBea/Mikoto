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

/// <summary>When a behaviour class runs relative to the others ( Unity's DefaultExecutionOrder ).</summary>
/// <remarks>Lower runs first, in every message; classes with the same order run in creation order.</remarks>
[AttributeUsage(AttributeTargets.Class, Inherited = true)]
public sealed class ExecutionOrderAttribute(int order) : Attribute
{
    public int Order { get; } = order;
}

/// <summary>The behaviour also runs in the editor outside Play ( Unity's ExecuteInEditMode ).</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = true)]
public sealed class ExecuteInEditModeAttribute : Attribute
{
}

/// <summary>Saves a non-public field with the behaviour and shows it in the Inspector, as public fields are.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class SerializeFieldAttribute : Attribute
{
}

/// <summary>A heading drawn above the field in the Inspector.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class HeaderAttribute(string header) : Attribute
{
    public string Header { get; } = header;
}

/// <summary>The text shown when the pointer rests on the field in the Inspector.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class TooltipAttribute(string tooltip) : Attribute
{
    public string Tooltip { get; } = tooltip;
}

/// <summary>A number field drawn as a slider between Min and Max.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class RangeAttribute(float min, float max) : Attribute
{
    public float Min { get; } = min;
    public float Max { get; } = max;
}

/// <summary>A number field ( or each component of a vector ) the Inspector keeps at Min or above.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class MinAttribute(float min) : Attribute
{
    public float Min { get; } = min;
}

/// <summary>A string field edited in a text box Lines high.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class MultilineAttribute(int lines = MultilineAttribute.DefaultLines) : Attribute
{
    public const int DefaultLines = 3;

    public int Lines { get; } = lines;
}

/// <summary>Saves the field but does not draw it in the Inspector.</summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class HideInInspectorAttribute : Attribute
{
}

/// <summary>The components or behaviours this behaviour needs on its actor; adding it in the editor adds them too.</summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = true, Inherited = true)]
public sealed class RequireComponentAttribute(params Type[] types) : Attribute
{
    public Type[] Types { get; } = types;
}

/// <summary>At most one behaviour of this class per actor.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = true)]
public sealed class DisallowMultipleComponentAttribute : Attribute
{
}

/// <summary>Where the behaviour appears in the editor's Add Component menu, as "Group/Name".</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class AddComponentMenuAttribute(string menu) : Attribute
{
    public string Menu { get; } = menu;
}

/// <summary>Lists a ScriptableAsset class in the Content Browser's Create menu.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class CreateAssetMenuAttribute : Attribute
{
    /// <summary>The menu entry, as "Group/Name"; the class name when empty.</summary>
    public string MenuName { get; set; } = "";

    /// <summary>The new file's name, without the extension.</summary>
    public string FileName { get; set; } = "";
}
