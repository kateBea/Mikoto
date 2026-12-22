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

/// <summary>Station 1. An outline that breathes: its width goes back and forth between two values.</summary>
public sealed class OutlinePulse : Behaviour
{
    public float NarrowWidth = 3.0f;
    public float WideWidth = 16.0f;

    [Tooltip("Seconds from one breath to the next.")]
    public float Period = 2.0f;

    private Outline _outline = null!;

    private void Start()
    {
        _outline = GetComponent<Outline>()!;
    }

    private void Update()
    {
        float phase = (float)Time.Elapsed / Period * 2.0f * Mathf.PI;
        _outline.Width = Mathf.Lerp(NarrowWidth, WideWidth, 0.5f + 0.5f * Mathf.Sin(phase));
    }
}
