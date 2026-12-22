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
/// On a wall with something outlined behind it. Each click changes how strongly that outline shows
/// where the wall is in front ( Outline.BehindObjects ).
/// </summary>
public sealed class WallSwitch : Behaviour
{
    public Actor? Target;

    [Tooltip("From 0, hidden behind the wall, to 1, as strong as in the open. Each click takes the next one.")]
    public float[] Steps = [1.0f, 0.3f, 0.0f];

    private int _step;

    private void OnMouseDown()
    {
        if (Target?.GetComponent<Outline>() is not { } outline)
        {
            return;
        }

        _step = (_step + 1) % Steps.Length;
        outline.BehindObjects = Steps[_step];
    }
}
