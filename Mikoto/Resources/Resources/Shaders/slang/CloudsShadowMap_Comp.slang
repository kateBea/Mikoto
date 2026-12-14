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

// Write the cloud shadow map ( 38a ): for each sun-space texel, march the column through every
// cloud that casts shadows, on the coarse profile ( see CloudCoarseExtinction ) and store its total optical depth and the depth range it spans.
// Receivers read it through Clouds_Shadow.slang. One cascade is refreshed per frame, in turn,
// unless the lighting was reset.

#include "Clouds_Common.slang"

static const uint kCloudShadowSamples = 24u;

// Empty texels put the range far above everything, so every receiver sees zero optical depth
// and bilinear filtering next to a cloud keeps the range above ground receivers.
static const float kCloudShadowEmptyDepth = 60000.0;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    CloudShadowRecord shadow = frame.mShadow;

    uint width;
    uint height;
    cloudOutputs[parameters.mOutput].GetDimensions( width, height );
    uint side = height;

    // parameters.mVolume is the first cascade to write; the dispatch covers one or all of them.
    uint2 texel = thread.xy + uint2( parameters.mVolume * side, 0 );

    if ( any( texel >= uint2( width, height ) ) ) {
        return;
    }

    uint cascade = texel.x / side;
    float2 xy = ( float2( texel.x % side, texel.y ) + 0.5 ) / side;
    float4 bounds = shadow.mCascades[cascade];
    float3 origin = bounds.xyz + ( shadow.mRight.xyz * ( xy.x - 0.5 ) + shadow.mUp.xyz * ( xy.y - 0.5 ) ) * 2 * bounds.w;
    float3 toSun = shadow.mToSun.xyz;

    // The column's extent through the casting clouds, as distances along the sun direction from
    // the cascade plane ( which passes through the cascade centre ).
    float top = -kCloudShadowEmptyDepth;
    float bottom = kCloudShadowEmptyDepth;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );
        float3 localOrigin = CloudLocalPosition( cloud, origin );
        float3 localDirection = mul( cloud.mWorldToLocal, float4( toSun, 0 ) ).xyz;
        float2 interval;

        // The column is a whole line: clouds below the cascade plane count too.
        if ( HasCloudFlag( cloud, kCloudCastsShadows ) && CloudLineInterval( localOrigin, localDirection, interval ) ) {
            bottom = min( bottom, interval.x );
            top = max( top, interval.y );
        }
    }

    float3 opticalDepth = 0;

    if ( top > bottom ) {
        float spacing = ( top - bottom ) / kCloudShadowSamples;

        for ( uint i = 0; i < kCloudShadowSamples; ++i ) {
            opticalDepth += CloudCoarseExtinction( frame, origin + toSun * ( bottom + ( i + 0.5 ) * spacing ), true ) * spacing;
        }
    }

    if ( all( opticalDepth <= 0 ) ) {
        top = kCloudShadowEmptyDepth;
        bottom = kCloudShadowEmptyDepth;
    }

    cloudOutputs[parameters.mOutput][texel] = float4( min( opticalDepth, kCloudMaxOpticalDepth ), 0 );
    cloudOutputs[parameters.mMetadata][texel] = float4( top, bottom, 0, 0 );
}
