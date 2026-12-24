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

// Filters and composites a UI layer ( GameUiReplay ). Colours are premultiplied throughout, and
// a source outside its bounds counts as transparent for blurs and shadows.

#include "base/GameUiFilter_Helpers.slang"
#include "base/GameUi_Clip.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

static const int kMaxBlurRadius = 9;
static const float kBlurRadiusSigmas = 3.0;

float4 SampleSource( float2 position ) {
    float2 size;
    textures[parameters.mSource].GetDimensions( size.x, size.y );

    // Half a texel in from the edge, so a filtered read never takes what lies outside.
    float2 inside = clamp( position, parameters.mBounds.xy + 0.5, max( parameters.mBounds.zw - 0.5, parameters.mBounds.xy + 0.5 ) );

    return textures[parameters.mSource].SampleLevel( samplers[parameters.mSamplerID], inside / size, 0 );
}

float4 SampleBounded( float2 position ) {
    bool inside = all( position >= parameters.mBounds.xy ) && all( position < parameters.mBounds.zw );

    return inside ? SampleSource( position ) : float4( 0 );
}

// A Gaussian along one axis: w( i ) = exp( -i^2 / ( 2 sigma^2 ) ), normalized, over three sigmas.
// Wide blurs run on a smaller image, so the radius stays short ( GameUiReplay::Blur ).
float4 Blur( float2 position ) {
    int radius = min( int( ceil( parameters.mSigma * kBlurRadiusSigmas ) ), kMaxBlurRadius );
    float4 sum = 0;
    float total = 0;

    for ( int i = -radius; i <= radius; ++i ) {
        float weight = exp( -float( i * i ) / ( 2 * parameters.mSigma * parameters.mSigma ) );
        sum += SampleBounded( position + parameters.mDirection * i ) * weight;
        total += weight;
    }

    return sum / total;
}

[shader( "fragment" )]
float4 main( float4 target : SV_Position ) : SV_Target0 {
    float2 position = target.xy * parameters.mScale + parameters.mOffset;

    if ( parameters.mMode == kGameUiFilterBlur ) {
        return Blur( position );
    }

    if ( parameters.mMode == kGameUiFilterMask ) {
        return SampleSource( position ) * textures[parameters.mSecond].Load( int3( int2( position ), 0 ) ).a;
    }

    GameUiFilter filter;

    if ( parameters.mFilter != kGameUiNoFilter ) {
        filter = ( ( BufferReference<GameUiFilter> )parameters.mFilters )[parameters.mFilter];
    }

    if ( parameters.mMode == kGameUiFilterShadow ) {
        return filter.mColor * SampleBounded( position ).a;
    }

    if ( parameters.mClipLevel != 0 && !IsInsideGameUiClip( textures[parameters.mSecond], parameters.mClipLevel, target.xy ) ) {
        discard;
    }

    float4 color = SampleSource( position );

    return parameters.mFilter != kGameUiNoFilter ? saturate( mul( filter.mMatrix, color ) ) : color;
}
