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

// CPU-mirrored shadow records and receiver-depth conventions. Directional/local projections and
// grass-contact lookup must compare depths in the corresponding map or camera space.

#pragma once

// CPU ShadowRecord has six slots. The sun uses four for its cascades and two for its layers ( SunShadow_Finish_Comp ).
static const uint kShadowFaceCapacity = 6;
static const uint kGrassLayerSlot = 4;
static const uint kSunLayerSlot = 5;
// Texture ID of a slot the frame did not fill.
static const uint kMissingShadowTexture = 0xffffffffu;

// ShadowRecord.mFlags.
static const uint kShadowSoftBit = 1u << 0;    // the filter is as wide as the light's size makes the edge
static const uint kShadowKeptShift = 8;        // a bit for each face that this frame didn't draw
static const uint kShadowNoiseShift = 16;      // changes the filter's pattern where frames are averaged

// Lamps have a tile of one texture for each face, named by where it starts and how large it is ( LampShadows.cc ).
static const uint kShadowTileStep = 64;
static const uint kShadowTilePlaceBits = 10;
static const uint kShadowTilePlaceMask = ( 1u << kShadowTilePlaceBits ) - 1;

// The filter spans one texel on either side of the center.
static const int kShadowPcfRadius = 1;

struct ShadowRecord {
    float4x4 mViewProjection[kShadowFaceCapacity];
    float4 mCascadeSplits;
    float4 mPositionRange;
    uint mTextureIDs[kShadowFaceCapacity]; // The sun: cascades 0..3, then its layers for grass and for everything else. Lamps: tiles of mAtlas.
    uint mFaceCount;
    int mLightType;
    // xy: constant/slope bias; directional meters, local normalized radius. z: the light's size, a tangent for the sun and
    // meters for lamps. w: how far a lamp's shadow has faded in.
    float4 mBias;
    uint64_t mPages;// ShadowPagesFrame of the sun, whose maps then hold only what isn't a mesh ( ShadowPages.slang ); 0 without
    uint mAtlas;
    uint mFlags;
};

// The 96-byte tail of ShadowRecord. Load this first, then fetch only the
// selected matrix from the buffer. Copying the six-matrix array into a local
// record forces dynamically indexed temporary arrays into the pixel shader.
struct ShadowMetadata {
    float4 mCascadeSplits;
    float4 mPositionRange;
    uint4 mTextureIDs0;
    uint2 mTextureIDs1;
    uint mFaceCount;
    int mLightType;
    float4 mBias;
    uint64_t mPages;
    uint mAtlas;
    uint mFlags;

    uint TextureID( uint face ) {
        // Scalar selection also avoids materializing a dynamically indexed
        // texture-ID array in the generated shader.
        switch ( face ) {
            case 0: {
                return mTextureIDs0.x;
            }
            case 1: {
                return mTextureIDs0.y;
            }
            case 2: {
                return mTextureIDs0.z;
            }
            case 3: {
                return mTextureIDs0.w;
            }
            case 4: {
                return mTextureIDs1.x;
            }
            case 5: {
                return mTextureIDs1.y;
            }
            default: {
                return 0xffffffffu;
            }
        }
    }
};

static const uint ShadowMetadataOffset = kShadowFaceCapacity * sizeof( float4x4 );
struct ShadowDrawParams {
    uint64_t mScene;
    uint64_t mInstances;

    uint64_t mPositions;// position-only paths: arena ( float3 ) or deformation cache ( float4 ) base; clusters: their list's head
    uint64_t mRecords;
    uint64_t mMaterials;
    uint mSampler;
    uint mRecord;
    uint mFace;
    uint mCapacity;// clusters: entries their list has room for

    uint64_t mPages;// ShadowPagesFrame, for casters drawn into its pages
    uint mLevel;
    uint mPadding;
};

struct ShadowVertexOutput {
    float3 mGraphNormal : TEXCOORD10;
    float4 mGraphColor : TEXCOORD11;
    float4 mPosition : SV_Position;
    nointerpolation uint mMaterialIndex : TEXCOORD0;
    float2 mUv0 : TEXCOORD1;
    float2 mUv1 : TEXCOORD2;
    float mVertexAlpha : TEXCOORD3;
    float3 mWorldPosition : TEXCOORD4;
    nointerpolation float4 mLightPositionRange : TEXCOORD5;
    nointerpolation int mLightType : TEXCOORD6;
    nointerpolation uint mAlphaMode : TEXCOORD7;
    nointerpolation uint mFaceFlags : TEXCOORD8;
    nointerpolation uint mDrawIdentity : TEXCOORD9;// slot + 1: object-space graph inputs read its placement
};

// Perspective z compresses most of a local light's range near 1. A fixed
// bias in that space can skip entire small casters. Store and compare radial
// distance for both point and spot lights so bias stays linear in light range.
float LocalShadowDepth( float3 world, float4 positionRange ) {
    return length( world - positionRange.xyz ) / max( positionRange.w, 0.000001 );
}

// Orthographic cascades have orthogonal, scaled world-to-NDC rows. Express
// the receiver's geometric plane in those coordinates and evaluate z at the
// actual texel center, including the center tap's subtexel displacement.
// Reusing the original z for every PCF tap makes a sloping plane shadow itself.
float DirectionalShadowReceiverDepth( float4x4 viewProjection, float2 texelUV, float3 receiverNdc, float3 normal ) {
    float3 right = viewProjection[0].xyz;
    float3 up = viewProjection[1].xyz;
    float3 depth = viewProjection[2].xyz;
    float denominator = dot( normal, depth );
    // A plane parallel to the light rays has no unique receiver intersection.
    if ( abs( denominator ) <= 1e-5 * length( normal ) * length( depth ) ) {
        return -1.0;
    }
    float3 plane = float3( dot( normal, right ) / dot( right, right ), dot( normal, up ) / dot( up, up ),
                           denominator / dot( depth, depth ) );
    float2 ndc = float2( texelUV.x * 2.0 - 1.0, 1.0 - texelUV.y * 2.0 );
    return receiverNdc.z - dot( plane.xy, ndc - receiverNdc.xy ) / plane.z;
}

// Compare at the texel center on the receiver's triangle plane. A PCF tap
// moves along that plane, not along a sphere at the original receiver distance.
// Reconstruct the perspective ray from the orthogonal rows of projection*view;
// this works for our symmetric point/spot projections without a matrix inverse.
float LocalShadowReceiverDepth( float4x4 viewProjection, float2 texelUV, float3 receiver, float3 normal,
                                float4 positionRange ) {
    float3 lightToReceiver = receiver - positionRange.xyz;
    float normalLength = length( normal );
    float planeDistance = dot( normal, lightToReceiver );
    // At contact the light lies on the receiver plane. Interpolated positions
    // and screen-space derivatives have float rounding error, which can change
    // the sign of this distance between triangles. Dividing it by a grazing
    // ray magnifies that error into large, angular false shadows. Treat distances
    // within float precision as coplanar, independent of the PCF ray direction.
    float planeTolerance = 1e-6 * normalLength * max( length( lightToReceiver ), 1e-6 );
    if ( normalLength <= 0.0 ||
         abs( planeDistance ) <= planeTolerance ) {
        return -1.0;
    }
    float2 ndc = float2( texelUV.x * 2.0 - 1.0, 1.0 - texelUV.y * 2.0 );
    float3 right = viewProjection[0].xyz;
    float3 up = viewProjection[1].xyz;
    float3 forward = viewProjection[3].xyz;
    float3 ray = forward + right * ( ndc.x / dot( right, right ) ) + up * ( ndc.y / dot( up, up ) );
    float denominator = dot( normal, ray );
    // A tap parallel to the plane or behind the light has no receiver.
    if ( abs( denominator ) <= 0.00001 * normalLength * length( ray ) ) {
        return -1.0;
    }
    float t = planeDistance / denominator;
    if ( t <= 0.0 ) {
        return -1.0;
    }
    return length( ray ) * t / max( positionRange.w, 0.000001 );
}

// Select the cubemap face with the largest absolute direction component. Its sign determines
// the positive or negative face.
uint PointShadowFace( float3 direction ) {
    float3 a = abs( direction );
    if ( a.x >= a.y && a.x >= a.z ) {
        return direction.x >= 0 ? 0 : 1;
    }
    if ( a.y >= a.z ) {
        return direction.y >= 0 ? 2 : 3;
    }
    return direction.z >= 0 ? 4 : 5;
}

/** The sun's finished visibility at a pixel ( SunShadow_Finish_Comp ): R the depth it was worked out for, G the visibility.
 * False for whatever lies elsewhere, such as glass in front of it or another sample of the pixel, which has to look for itself. */
bool LoadSunLayer( Texture2D<float4> layer, float3 screenPosition, out float visibility ) {
    static const float kSameDepth = 2e-6;
    uint width;
    uint height;
    layer.GetDimensions( width, height );
    int2 pixel = clamp( int2( screenPosition.xy ), 0, int2( width, height ) - 1 );
    float2 data = layer.Load( int3( pixel, 0 ) ).rg;
    visibility = data.g;
    return abs( data.r - screenPosition.z ) <= kSameDepth;
}
