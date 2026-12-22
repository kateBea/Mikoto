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

// Draws a clip shape into the clip mask: it adds one where it covers, or writes zero for an
// inverse mask. Draws at level n then show where n shapes cover them.

#include "base/GameUi_Helpers.slang"

[shader( "fragment" )]
float4 main( GameUiVaryings input ) : SV_Target0 {
    return float4( LoadGameUiDraw().mClipLevel / kGameUiClipSteps, 0, 0, 0 );
}
