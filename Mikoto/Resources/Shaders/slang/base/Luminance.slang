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

// Luminance: how much light a colour is, whatever it looks like ( Lightness.slang ).

#pragma once

// The weights of linear Rec. 709's primaries ( ITU-R BT.709 ).
static const float3 kRec709Luminance = float3( 0.2126, 0.7152, 0.0722 );

float GetLuminance( float3 color ) {
    return dot( color, kRec709Luminance );
}
