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

// A capture view's final image: the scene's linear HDR radiance before exposure and tone mapping,
// copied out unchanged ( PresentationModule::RegisterRadianceExport ). Reflection probes prefilter it.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShaderConstants.slang"

struct ExportParams {
    uint mSource;
    uint mDestination;
    uint mWidth;
    uint mHeight;
};

MKT_DECLARE_PUSH_CONSTANT( ExportParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= uint2( parameters.mWidth, parameters.mHeight ) ) ) {
        return;
    }

    images[parameters.mDestination][thread.xy] = float4( textures[parameters.mSource].Load( int3( thread.xy, 0 ) ).rgb, 1.0 );
}
