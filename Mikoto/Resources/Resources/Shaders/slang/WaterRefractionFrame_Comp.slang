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

#include "base/Memory_Helpers.slang"
#include "base/WaterRefractionFrame_Helpers.slang"

struct Parameters {
    Pointer mCamera;
    Pointer mFrame;
    Pointer mPlane;
    uint2 mDimensions;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( 1, 1, 1 )]
void main() {
    RWBufferReference<WaterRefractionFrame> frames = ( RWBufferReference<WaterRefractionFrame> )parameters.mFrame;
    WaterRefractionFrame frame = ( WaterRefractionFrame )0;
    frame.mPlane = LoadBufferValue<float4>( parameters.mPlane, 0 );
    frame.mCamera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    frame.mCamera = GetWaterRefractionCamera( frame.mCamera );
    frame.mCamera.mScreenDimensions.xy = float2( parameters.mDimensions );
    frames[0] = frame;
}
