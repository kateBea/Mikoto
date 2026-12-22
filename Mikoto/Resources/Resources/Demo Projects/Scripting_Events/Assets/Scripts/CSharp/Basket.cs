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
/// Station 6. Counts what is attached under it. The orbs decide: each click attaches one here or
/// lets it go again.
/// </summary>
public sealed class Basket : Behaviour
{
    public Actor? Label;

    private void Start()
    {
        Show();
    }

    private void OnTransformChildrenChanged()
    {
        EventLog.Write($"{Actor.Name}: OnTransformChildrenChanged, {Transform.ChildCount} now");
        Show();
    }

    private void Show()
    {
        if (Label?.GetComponent<Text>() is { } label)
        {
            label.Value = $"{Transform.ChildCount} attached";
        }
    }
}
