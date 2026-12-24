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
/// Station 6. Click it to attach it to the basket, which turns: a child turns along. Click again
/// to let it go.
/// </summary>
public sealed class BasketOrb : Behaviour
{
    public Actor? Basket;
    public Color Free = new(0.35f, 0.6f, 0.95f, 1.0f);
    public Color Attached = new(0.4f, 0.9f, 0.5f, 1.0f);

    private void Start()
    {
        GetComponent<Renderer>()!.Color = Free;
    }

    private void OnMouseDown()
    {
        Transform.SetParent(Transform.Parent is null ? Basket?.Transform : null);
    }

    private void OnTransformParentChanged()
    {
        EventLog.Write($"{Actor.Name}: OnTransformParentChanged");
        GetComponent<Renderer>()!.Color = Transform.Parent is null ? Free : Attached;
    }
}
