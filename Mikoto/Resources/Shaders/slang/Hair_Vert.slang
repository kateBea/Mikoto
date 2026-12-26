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

// Raster strands ( HairModule ): each segment of a drawn strand is a camera-facing quad of two
// triangles, six vertices. Vertex v of the draw belongs to drawn strand k = v / ( 6 ( P - 1 ) ),
// which is strand ( k stride ) mod n of the groom, so a level of detail's subset spreads over the
// whole groom. The quad's corners sit at the segment's two points, offset by half the strand's
// width along s = normalize( T x ( eye - p ) ), with T the tangent averaged over the point's
// neighbours.
//
// Width is 2 r times the LOD's width scale. A strand thinner than parameters.mMinimumPixels on
// screen is widened to it, and its coverage ( true width over drawn width ) becomes its opacity
// in Hair_Frag's order-independent blending.

#include "base/DeferredSurface.slang"
#include "base/HairRaster_Helpers.slang"

// Corners of a segment's quad: ( which end, which side ).
static const uint2 kQuadCorners[6] = { uint2( 0, 0 ), uint2( 0, 1 ), uint2( 1, 0 ), uint2( 1, 0 ), uint2( 0, 1 ), uint2( 1, 1 ) };

[shader( "vertex" )]
HairVaryings main( uint vertex : SV_VertexID ) {
    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, parameters.mGroom );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    uint points = parameters.mPoints;
    uint perStrand = ( points - 1 ) * 6;
    uint drawn = vertex / perStrand;
    uint local = uint( ( uint64_t( drawn ) * parameters.mStride ) % uint64_t( parameters.mCount ) );
    uint first = local * points;

    uint corner = vertex % perStrand;
    uint2 quad = kQuadCorners[corner % 6];
    uint point = corner / 6 + quad.x;
    float side = quad.y == 0 ? -1.0 : 1.0;

    float4 current = LoadBufferValue<float4>( parameters.mPositions, ( first + point ) * sizeof( float4 ) );
    float3 before = LoadBufferValue<float4>( parameters.mPositions, ( first + ( point > 0 ? point - 1 : 0 ) ) * sizeof( float4 ) ).xyz;
    float3 after = LoadBufferValue<float4>( parameters.mPositions, ( first + min( point + 1, points - 1 ) ) * sizeof( float4 ) ).xyz;
    float3 tangent = normalize( after - before + 1e-9 );

    float3 toEye = camera.mViewPosition.xyz - current.xyz;
    float3 across = cross( tangent, toEye );
    across = dot( across, across ) > 1e-12 ? normalize( across ) : float3( 1, 0, 0 );

    // Projected width in pixels: w ( H / 2 ) P11 / clip w.
    float width = 2.0 * current.w * parameters.mWidthScale;
    float2 uv = float2( 0.0 );

    // Cards lie as their strands do, and show them in their picture.
    if ( parameters.mCards != 0 ) {
        HairCardRecord card = LoadBufferValue<HairCardRecord>( parameters.mCards, local * sizeof( HairCardRecord ) );
        across = LoadBufferValue<float4>( parameters.mSides, ( first + point ) * sizeof( float4 ) ).xyz;
        uv = card.mPicture.xy + card.mPicture.zw * float2( 0.5 + 0.5 * side, float( point ) / float( points - 1 ) );
    }

    float4 centre = CameraClipPosition( float4( current.xyz, 1.0 ), camera );
    float pixels = width * 0.5 * camera.mScreenDimensions.y * camera.mProjection[1][1] / max( centre.w, 1e-6 );
    float coverage = 1.0;

    if ( parameters.mCards == 0 && pixels < parameters.mMinimumPixels ) {
        coverage = pixels / parameters.mMinimumPixels;
        width *= parameters.mMinimumPixels / max( pixels, 1e-6 );
    }

    float3 world = current.xyz + across * ( side * 0.5 * width );

    HairVaryings output;
    output.mRadiance = float3( 0.0 );
    output.mStep = float3( 0.0 );
    output.mUv = uv;

    if ( parameters.mLight != 0 ) {
        output.mRadiance = UnpackSurfaceEmission( LoadBufferValue<uint>( parameters.mLight, ( parameters.mFirstLight + drawn * points + point ) * sizeof( uint ) ) );
    }

    // A groom that starts anew came from nowhere.
    if ( parameters.mPrevious != 0 && ( groom.mOptions.x & kHairResetBit ) == 0 ) {
        output.mStep = LoadBufferValue<float4>( parameters.mPrevious, ( first + point ) * sizeof( float4 ) ).xyz - current.xyz;
    }

    output.mWorld = world;
    output.mTangent = tangent;
    output.mStrand = float4( coverage, float( point ) / float( points - 1 ), side, 0.0 );
    output.mPosition = CameraClipPosition( float4( world, 1.0 ), camera );
    return output;
}
