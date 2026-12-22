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

// The water surface in an actor mask. The vertex stage is WaterPlane_Vert.

#include "base/Water_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( WaterParameters, parameters );

[shader( "fragment" )]
uint main( WaterVaryings input ) : SV_Target0 {
    return parameters.mActor;
}
