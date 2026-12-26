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

/// <summary>A cover that slides over the hole in a roof.</summary>
public sealed class Skylight : Behaviour
{
    public Vector3 Closed;
    public Vector3 Open;

    [Tooltip("0 is closed, 100 open.")]
    public float Percent = 100;

    private void Awake()
    {
        Slide();
        Demo.AddControls(panel => panel.Slider("Skylight", 0, 100, "%", () => Percent, percent => { Percent = percent; Slide(); }, 1));
    }

    private void Slide() => Transform.LocalPosition = Vector3.Lerp(Closed, Open, Percent / 100);
}
