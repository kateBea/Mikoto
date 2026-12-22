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
/// Station 7. C# reads and changes a Lua behaviour's fields by name, and gives an actor behaviours
/// while the game runs: one of its own language, which it gets back, and one written in Lua.
/// </summary>
public sealed class LanguageBridge : Behaviour
{
    private const string LuaClass = "Counter";

    public Actor? Counter;
    public Actor? Target;
    public Actor? Label;

    private void Update()
    {
        if (Counter is null || Label?.GetComponent<Text>() is not { } label)
        {
            return;
        }

        label.Value = $"Lua counted to {Counter.GetBehaviourFloat(LuaClass, "Count"):0}\nclick: back to 0, twice as fast";
    }

    private void OnMouseDown()
    {
        if (Counter is not null)
        {
            Counter.SetBehaviourFloat(LuaClass, "Count", 0.0f);
            Counter.SetBehaviourFloat(LuaClass, "PerSecond", Counter.GetBehaviourFloat(LuaClass, "PerSecond") * 2.0f);
        }

        if (Target is null || Target.HasBehaviour("Turning"))
        {
            return;
        }

        // The C# one comes back with Awake done; the Lua one is reached by name.
        Target.AddComponent<Turning>()!.DegreesPerSecond = 120.0f;
        Target.AddBehaviour("Bobbing", BehaviourLanguage.Lua);
        EventLog.Write($"{Target.Name}: AddComponent<Turning>, AddBehaviour( \"Bobbing\" )");
    }
}
