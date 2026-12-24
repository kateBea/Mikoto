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
/// Station 1. A block that answers the pointer: it lights up under it, sinks while held and turns
/// as the mouse is dragged.
/// </summary>
public sealed class PointerBlock : Behaviour
{
    public Color Idle = new(0.25f, 0.3f, 0.4f, 1.0f);
    public Color Hovered = new(0.95f, 0.75f, 0.3f, 1.0f);
    public Color Held = new(0.9f, 0.25f, 0.2f, 1.0f);

    [Tooltip("How far it sinks while held, in metres.")]
    public float PressDepth = 0.12f;

    [Tooltip("Degrees turned per pixel dragged.")]
    public float DragSpeed = 0.6f;

    private Renderer _renderer = null!;
    private Vector3 _rest;
    private bool _held;

    private void Start()
    {
        _renderer = GetComponent<Renderer>()!;
        _rest = Transform.Position;
        _renderer.Color = Idle;
    }

    private void OnMouseEnter()
    {
        EventLog.Write($"{Actor.Name}: OnMouseEnter");
        _renderer.Color = _held ? Held : Hovered;
    }

    private void OnMouseExit()
    {
        EventLog.Write($"{Actor.Name}: OnMouseExit");
        _renderer.Color = _held ? Held : Idle;
    }

    private void OnMouseDown()
    {
        EventLog.Write($"{Actor.Name}: OnMouseDown");
        _held = true;
        _renderer.Color = Held;
        Transform.Position = _rest + Vector3.Down * PressDepth;
    }

    private void OnMouseDrag()
    {
        Transform.Rotate(new Vector3(0.0f, Input.MouseDelta.X * DragSpeed, 0.0f));
    }

    private void OnMouseUp()
    {
        EventLog.Write($"{Actor.Name}: OnMouseUp");
        _held = false;
        _renderer.Color = Idle;
        Transform.Position = _rest;
    }
}
