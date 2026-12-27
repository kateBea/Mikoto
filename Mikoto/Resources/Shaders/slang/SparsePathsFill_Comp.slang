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


// Fills the pixels that had no path in this frame ( base/SparsePaths.slang ) with the light of alike pixels beside
// them. Light is borrowed without the surface's colors, so textures stay sharp.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/SparsePaths.slang"

struct Parameters {
    uint mColor;
    uint mDiffuse; // zero where the light doesn't come in parts
    uint mSpecular;
    uint mBase;
    uint mDiffuseAlbedo;
    uint mSpecularAlbedo;
    uint mNormal;
    uint mDepth;
    uint mPattern;
    uint mFrame;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const uint kGroupSize = 8;
static const float kLeastAlbedo = 0.01;
static const float kLeastNormalCosine = 0.9;
static const float kMostDepthChange = 0.05;
static const float kUnlikeWeight = 1e-3;// counts only where nothing alike is near
static const float kMaxLight = 65000.0;

[shader( "compute" )]
[numthreads( kGroupSize, kGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 pixel = thread.xy;
    uint2 size;
    images[parameters.mColor].GetDimensions( size.x, size.y );

    if ( any( pixel >= size ) || !IsSparseTurn( parameters.mPattern, pixel, parameters.mFrame ) || images[parameters.mColor][pixel].a != kSparseGap ) {
        return;
    }

    float3 normal = images[parameters.mNormal][pixel].xyz;
    float depth = images[parameters.mDepth][pixel].x;
    float3 diffuseAlbedo = images[parameters.mDiffuseAlbedo][pixel].rgb;
    float3 specularAlbedo = images[parameters.mSpecularAlbedo][pixel].rgb;
    bool isSplit = parameters.mDiffuse != 0;

    float3 light = 0.0;
    float4 diffuse = 0.0;
    float4 specular = 0.0;
    float3 base = 0.0;
    float weights = 0.0;

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int2 place = int2( pixel ) + int2( x, y );

            if ( any( place < 0 ) || any( place >= int2( size ) ) || IsSparseTurn( parameters.mPattern, uint2( place ), parameters.mFrame ) ) {
                continue;
            }

            float4 color = images[parameters.mColor][place];
            bool isAlike = color.a != kSparseOwnLight && dot( images[parameters.mNormal][place].xyz, normal ) > kLeastNormalCosine &&
                abs( images[parameters.mDepth][place].x - depth ) < kMostDepthChange * depth;
            float weight = isAlike ? 1.0 : kUnlikeWeight;
            float3 otherDiffuse = max( images[parameters.mDiffuseAlbedo][place].rgb, kLeastAlbedo );
            float3 otherSpecular = max( images[parameters.mSpecularAlbedo][place].rgb, kLeastAlbedo );
            weights += weight;

            if ( isSplit ) {
                float4 value = images[parameters.mDiffuse][place];
                diffuse += weight * float4( value.rgb / otherDiffuse, value.a );
                value = images[parameters.mSpecular][place];
                specular += weight * float4( value.rgb / otherSpecular, value.a );
                base += weight * ( isAlike ? images[parameters.mBase][place].rgb : float3( 0.0 ) );
            }
            else {
                light += weight * color.rgb / ( otherDiffuse + otherSpecular );
            }
        }
    }

    float scale = weights > 0.0 ? 1.0 / weights : 0.0;

    if ( !isSplit ) {
        images[parameters.mColor][pixel] = float4( min( light * scale * ( diffuseAlbedo + specularAlbedo ), kMaxLight ), 1.0 );
        return;
    }

    diffuse *= scale;
    specular *= scale;
    base *= scale;
    diffuse.rgb = min( diffuse.rgb * diffuseAlbedo, kMaxLight );
    specular.rgb = min( specular.rgb * specularAlbedo, kMaxLight );
    images[parameters.mDiffuse][pixel] = diffuse;
    images[parameters.mSpecular][pixel] = specular;
    images[parameters.mBase][pixel] = float4( base, 1.0 );
    images[parameters.mColor][pixel] = float4( min( diffuse.rgb + specular.rgb + base, kMaxLight ), 1.0 );
}
