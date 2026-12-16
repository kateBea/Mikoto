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

// Projected decals, applied to a surface's material before lighting, the same way in every path:
// forward shading, the visibility buffer, transparent surfaces that ask for them, terrain, and the
// ray-traced and path-traced hit shading. Raster finds a pixel's decals through the view's cluster
// grid ( ClusterItems_Helpers, binned by DecalCulling_Comp ); rays, which have no cluster, walk a
// small BVH over the decal boxes built on the CPU ( DecalModule ).
//
// This follows clustered decals as Godot 4 and id Tech 6 do them, with bindless textures in place
// of an atlas, as MJP describes:
//   https://docs.godotengine.org/en/stable/classes/class_decal.html
//   https://www.adriancourreges.com/blog/2016/09/09/doom-2016-graphics-study/
//   https://therealmjp.github.io/posts/bindless-texturing-for-deferred-rendering-and-decals
//
// A decal is a box. Its record maps world space into the box's unit space p in [ -1/2, 1/2 ]^3,
// projecting along the box's local -Y ( as Godot does: a decal with no rotation lands on the floor ):
//
//   p = M_world->decal * x,    inside when max( |p.x|, |p.y|, |p.z| ) <= 1/2
//   uv = ( p.x + 1/2, p.z + 1/2 ) * tiling + offset
//
// Its weight on a surface point multiplies the texture's alpha, the opacity and three fades:
//
//   angle:     a = smoothstep( cos theta_end, cos theta_start, dot( n_geometric, Y_decal ) )
//   depth:     d = saturate( ( 1/2 - |p.y| ) / ( depthFade / 2 ) )                ( near the box's ends )
//   distance:  f = 1 - saturate( ( |x - camera| - begin ) / length )
//
// and the weight w blends each channel the decal writes, in the decals' sort order ( later on top ):
//
//   base     = lerp( base, decal colour, w * albedoMix )
//   rough    = lerp( rough, decal roughness, w ),   metal likewise
//   occlusion *= lerp( 1, decal occlusion, w )
//   emission += decal emission * w
//   normal   = normalize( lerp( n, F( n ) * t, w ) )
//
// The decal's tangent-space normal t is applied in a frame F( n ) = [ T, B, n ] built around the
// surface's own shading normal, T being the decal's X axis made orthogonal to n. That is Reoriented
// Normal Mapping of the decal's detail over the surface ( the surface normal is +Z of its own frame ),
// so normal maps underneath are kept, not flattened:
//   https://blog.selfshadow.com/publications/blending-in-detail/

#pragma once

#include "ClusterItems_Helpers.slang"
#include "ClusteringLights_Helpers.slang"
#include "Memory_Helpers.slang"

static const uint kDecalMaxPerCluster = 32;
// Decals a ray can gather at one point; beyond these the farthest in sort order are dropped.
static const uint kDecalMaxPerHit = 16;
static const uint kDecalBvhStackSize = 32;
static const uint kDecalInvalidTexture = 0xFFFFFFFFu;
// Every decal layer ( scene::kDecalLayersAll ), for receivers that take them all ( terrain ).
static const uint kDecalLayersAll = 0xFFu;

// DecalRecord::mTextures slots.
static const uint kDecalTextureBaseColor = 0;
static const uint kDecalTextureNormal = 1;
static const uint kDecalTextureOrm = 2;
static const uint kDecalTextureEmission = 3;

// DecalRecord::mFlags: the channels written, then how each texture is stored. Mirrors DecalChannel
// and the kDecal* bits in DecalModule.hh.
static const uint kDecalChannelColor = 1u << 0;
static const uint kDecalChannelNormal = 1u << 1;
static const uint kDecalChannelRoughness = 1u << 2;
static const uint kDecalChannelMetallic = 1u << 3;
static const uint kDecalChannelOcclusion = 1u << 4;
static const uint kDecalChannelEmission = 1u << 5;
static const uint kDecalChannelAll = ( 1u << 6 ) - 1u;
static const uint kDecalAffectsTransparentBit = 1u << 8;
// Colour stored in a UNORM format holding sRGB values: decoded here.
static const uint kDecalDecodeBaseColorBit = 1u << 9;
static const uint kDecalDecodeEmissionBit = 1u << 10;
// Data ( normal, ORM ) stored in an sRGB format: the sampler decoded it, so it is encoded back.
static const uint kDecalEncodeNormalBit = 1u << 11;
static const uint kDecalEncodeOrmBit = 1u << 12;
// The textures are atlases: mFrameRect picks the frame ( DecalFrames ).
static const uint kDecalFrameBit = 1u << 13;
// A material decal: drawn into the DBuffer ( base/DecalBuffer_Helpers ), not by ApplyDecal.
static const uint kDecalMaterialBit = 1u << 14;

// Below this weight a decal changes nothing visible and is skipped.
static const float kDecalMinWeight = 1.0 / 512.0;
static const float kDecalMinFade = 1e-4;

struct DecalRecord {
    float4 mWorldToDecal[3];// rows of the affine world -> unit box map
    float4 mCenter;         // world centre of the box
    float4 mHalfAxes[3];    // the box's world axes, each scaled by half its size ( X, Y = projection, Z )
    float4 mTint;           // rgb multiplies the colour; a is the opacity
    float4 mUvTransform;    // tiling xy, offset zw
    float4 mFrameRect;      // an atlas frame: scale xy, offset zw in texture space ( kDecalFrameBit )
    float4 mFactors;        // albedo mix, normal strength, emission strength, roughness without an ORM map
    float4 mFade;           // metallic without an ORM map, cos( angle fade start ), cos( angle fade end ), depth fade
    float4 mDistanceFade;   // begin, 1 / length ( 0: off ), unused, unused
    uint4 mTextures;        // base colour, normal, ORM, emission: bindless indices, kDecalInvalidTexture for none
    uint mSampler;
    uint mFlags;
    uint mLayers;           // decal layers it lands on ( kGeometryDecalLayer* of the receiver )
    uint mMaterial;         // kDecalMaterialBit: its row of DecalFrame::mMaterials
};

// Mirrors DecalFrame in DecalModule.hh. The float4 leads so the C++ and shader layouts agree.
struct DecalFrame {
    float4 mGridSize;     // the light clusters' grid ( x, y, z slices )
    uint64_t mRecords;    // DecalRecord[ mCount ], sorted by sort order
    uint64_t mClusters;   // cluster item lists ( ClusterItems_Helpers ), kDecalMaxPerCluster each
    uint64_t mBvh;        // DecalBvhNode[ mBvhNodes ], then uint record indices
    uint64_t mMaterials;  // MaterialParameters per decal material
    uint64_t mDecalBuffer;// the DBuffer's planes ( DecalBuffer_Helpers )
    uint mCount;
    uint mClusterCount;
    uint mBvhNodes;
    uint mMaterialDecals; // decals drawn through the DBuffer, boxes and meshes; 0 skips it
    uint mBufferWidth;
    uint mBufferHeight;
    uint mMeshDecals;     // DBuffer mesh decals ( base/DecalMeshId_Helpers ); 0 skips their IDs
    uint mPadding;
};

// A BVH node over the decal boxes' world bounds. Interior: mMin.w holds the left child's index and
// the right child follows it. Leaf: mMax.w holds the count of record indices from mMin.w on.
struct DecalBvhNode {
    float4 mMin;
    float4 mMax;
};

// The material values decals blend into.
struct DecalSurface {
    float3 mBaseColor;
    float mRoughness;
    float mMetallic;
    float mOcclusion;
    float3 mEmission;
    float3 mNormal;// shading normal, world space, unit length
};

// Where a decal is evaluated: the point, its screen footprint ( world-space change per pixel, for
// mip selection; zero samples the top mip ), the geometric normal and who receives.
struct DecalReceiver {
    float3 mPosition;
    float3 mPositionDx;
    float3 mPositionDy;
    float3 mGeometricNormal;
    float3 mViewPosition;// camera position in world space, for the distance fade
    uint mLayers;
    bool mTransparent;
};

// The shader's own texture and sampler arrays.
interface IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy );
};

// IEC 61966-2-1 sRGB transfer functions: https://www.color.org/chardata/rgb/srgb.xalter
float3 DecalSrgbToLinear( float3 value ) {
    return select( value <= 0.04045, value / 12.92, pow( ( value + 0.055 ) / 1.055, 2.4 ) );
}

float3 DecalLinearToSrgb( float3 value ) {
    return select( value <= 0.0031308, value * 12.92, 1.055 * pow( value, 1.0 / 2.4 ) - 0.055 );
}

DecalFrame LoadDecalFrame( uint64_t address ) {
    return LoadBufferValue<DecalFrame>( address, 0 );
}

DecalRecord LoadDecalRecord( DecalFrame frame, uint index ) {
    return LoadBufferValue<DecalRecord>( frame.mRecords, index * sizeof( DecalRecord ) );
}

float3 DecalTransformPoint( DecalRecord decal, float3 position ) {
    float4 p = float4( position, 1.0 );
    return float3( dot( decal.mWorldToDecal[0], p ), dot( decal.mWorldToDecal[1], p ), dot( decal.mWorldToDecal[2], p ) );
}

float3 DecalTransformVector( DecalRecord decal, float3 direction ) {
    return float3( dot( decal.mWorldToDecal[0].xyz, direction ), dot( decal.mWorldToDecal[1].xyz, direction ),
        dot( decal.mWorldToDecal[2].xyz, direction ) );
}

float4 SampleDecalTexture<T : IDecalTextures>( T textures, DecalRecord decal, uint slot, float2 uv, float2 dx, float2 dy ) {
    return textures.SampleGrad( decal.mTextures[slot], decal.mSampler, uv, dx, dy );
}

// Blends one decal into the surface, writing only the channels in @p channels ( the shading normal
// is often known later than the colour, so a pass can take the normals separately ). False when the
// point is outside its box or the decal does not apply.
// The decal's weight at a point p of its box ( unit space ): the angle fade against the geometric
// normal, so normal maps do not punch holes in the decal, the depth fade toward the ends of the
// projection, the distance fade from the camera, and the tint's opacity.
float GetDecalWeight( DecalRecord decal, DecalReceiver receiver, float3 p ) {
    float3 up = normalize( decal.mHalfAxes[1].xyz );
    float facing = dot( receiver.mGeometricNormal, up );
    float weight = smoothstep( decal.mFade.z, decal.mFade.y, facing );

    weight *= saturate( ( 0.5 - abs( p.y ) ) / max( decal.mFade.w * 0.5, kDecalMinFade ) );
    if ( decal.mDistanceFade.y > 0.0 ) {
        float distance = length( receiver.mPosition - receiver.mViewPosition );
        weight *= 1.0 - saturate( ( distance - decal.mDistanceFade.x ) * decal.mDistanceFade.y );
    }

    return weight * decal.mTint.a;
}

struct DecalUv {
    float2 mUv;
    float2 mDx;
    float2 mDy;
};

// UVs and their screen derivatives in the box: the box map is affine, so the world footprint maps
// through its linear part. An atlas frame wraps the tiled uv inside the frame's rectangle,
// uv' = offset + frac( uv ) * scale; the gradients scale with it but come from the unwrapped uv, so
// the mip stays put at the seams.
DecalUv GetDecalUv( DecalRecord decal, DecalReceiver receiver, float3 p ) {
    float2 tiling = decal.mUvTransform.xy;

    DecalUv result;
    result.mUv = ( p.xz + 0.5 ) * tiling + decal.mUvTransform.zw;
    result.mDx = DecalTransformVector( decal, receiver.mPositionDx ).xz * tiling;
    result.mDy = DecalTransformVector( decal, receiver.mPositionDy ).xz * tiling;

    if ( ( decal.mFlags & kDecalFrameBit ) != 0 ) {
        result.mUv = decal.mFrameRect.zw + frac( result.mUv ) * decal.mFrameRect.xy;
        result.mDx *= decal.mFrameRect.xy;
        result.mDy *= decal.mFrameRect.xy;
    }

    return result;
}

// A tangent-space detail normal ( glTF / OpenGL: +X along u, +Y toward the image's top, the box's -Z )
// in a frame built around the normal n, T being the box's X axis made orthogonal to n.
float3 ProjectDecalNormal( DecalRecord decal, float3 n, float3 detail ) {
    float3 axisX = decal.mHalfAxes[0].xyz;
    float3 tangent = axisX - n * dot( axisX, n );
    // A surface facing along the box's X axis has no projected tangent: any perpendicular serves.
    float3 fallback = abs( n.y ) < 0.99 ? cross( float3( 0.0, 1.0, 0.0 ), n ) : cross( float3( 1.0, 0.0, 0.0 ), n );
    tangent = normalize( dot( tangent, tangent ) > kDecalMinFade ? tangent : fallback );
    float3 bitangent = cross( n, tangent );
    // Keep the bitangent on the box's -Z side, whichever way the frame's cross product turned.
    bitangent *= dot( bitangent, -decal.mHalfAxes[2].xyz ) < 0.0 ? -1.0 : 1.0;

    return normalize( tangent * detail.x + bitangent * detail.y + n * max( detail.z, kDecalMinFade ) );
}

bool ApplyDecal<T : IDecalTextures>( T textures, DecalRecord decal, DecalReceiver receiver, uint channels, inout DecalSurface surface ) {
    if ( ( decal.mLayers & receiver.mLayers ) == 0 || ( receiver.mTransparent && ( decal.mFlags & kDecalAffectsTransparentBit ) == 0 ) ) {
        return false;
    }

    uint writes = decal.mFlags & channels;
    if ( ( writes & kDecalChannelAll ) == 0 ) {
        return false;
    }

    float3 p = DecalTransformPoint( decal, receiver.mPosition );
    if ( any( abs( p ) > 0.5 ) ) {
        return false;
    }

    float weight = GetDecalWeight( decal, receiver, p );
    if ( weight < kDecalMinWeight ) {
        return false;
    }

    DecalUv coordinates = GetDecalUv( decal, receiver, p );
    float2 uv = coordinates.mUv;
    float2 uvDx = coordinates.mDx;
    float2 uvDy = coordinates.mDy;

    // The ORM map is only read for the channels that use it.
    bool needsOrm = ( writes & ( kDecalChannelRoughness | kDecalChannelMetallic | kDecalChannelOcclusion ) ) != 0;

    float4 color = float4( 1.0 );
    if ( decal.mTextures[kDecalTextureBaseColor] != kDecalInvalidTexture ) {
        color = SampleDecalTexture( textures, decal, kDecalTextureBaseColor, uv, uvDx, uvDy );
        if ( ( decal.mFlags & kDecalDecodeBaseColorBit ) != 0 ) {
            color.rgb = DecalSrgbToLinear( color.rgb );
        }
    }

    color.rgb *= decal.mTint.rgb;
    weight *= color.a;
    if ( weight < kDecalMinWeight ) {
        return false;
    }

    if ( ( writes & kDecalChannelColor ) != 0 ) {
        surface.mBaseColor = lerp( surface.mBaseColor, color.rgb, weight * decal.mFactors.x );
    }

    // ORM: occlusion, roughness, metallic, as glTF packs them. Without a map the record's values apply.
    float3 orm = float3( 1.0, decal.mFactors.w, decal.mFade.x );
    if ( needsOrm && decal.mTextures[kDecalTextureOrm] != kDecalInvalidTexture ) {
        orm = SampleDecalTexture( textures, decal, kDecalTextureOrm, uv, uvDx, uvDy ).rgb;
        if ( ( decal.mFlags & kDecalEncodeOrmBit ) != 0 ) {
            orm = DecalLinearToSrgb( orm );
        }
    }

    if ( ( writes & kDecalChannelRoughness ) != 0 ) {
        surface.mRoughness = lerp( surface.mRoughness, orm.g, weight );
    }

    if ( ( writes & kDecalChannelMetallic ) != 0 ) {
        surface.mMetallic = lerp( surface.mMetallic, orm.b, weight );
    }

    if ( ( writes & kDecalChannelOcclusion ) != 0 ) {
        surface.mOcclusion *= lerp( 1.0, orm.r, weight );
    }

    // Emission: its own map, else the decal's colour, scaled by the emission strength.
    if ( ( writes & kDecalChannelEmission ) != 0 && decal.mFactors.z > 0.0 ) {
        float3 emission = color.rgb;
        if ( decal.mTextures[kDecalTextureEmission] != kDecalInvalidTexture ) {
            emission = SampleDecalTexture( textures, decal, kDecalTextureEmission, uv, uvDx, uvDy ).rgb * decal.mTint.rgb;
            if ( ( decal.mFlags & kDecalDecodeEmissionBit ) != 0 ) {
                emission = DecalSrgbToLinear( emission );
            }
        }

        surface.mEmission += emission * decal.mFactors.z * weight;
    }

    if ( ( writes & kDecalChannelNormal ) != 0 && decal.mTextures[kDecalTextureNormal] != kDecalInvalidTexture ) {
        float3 encoded = SampleDecalTexture( textures, decal, kDecalTextureNormal, uv, uvDx, uvDy ).rgb;
        if ( ( decal.mFlags & kDecalEncodeNormalBit ) != 0 ) {
            encoded = DecalLinearToSrgb( encoded );
        }

        float3 detail = encoded * 2.0 - 1.0;
        detail.xy *= decal.mFactors.y;

        float3 n = surface.mNormal;
        surface.mNormal = normalize( lerp( n, ProjectDecalNormal( decal, n, detail ), weight ) );
    }

    return true;
}

// Raster: the decals binned into the pixel's cluster. viewPosition is the point in view space and
// fragCoord its pixel position; the grid matches the lights' ( ComputeTileIndex ).
void ApplyClusteredDecals<T : IDecalTextures>( T textures, uint64_t frameAddress, float3 viewPosition, float4 fragCoord,
    float2 planes, float2 screenDimensions, DecalReceiver receiver, uint channels, inout DecalSurface surface ) {
    if ( frameAddress == 0 || channels == 0 ) {
        return;
    }

    DecalFrame frame = LoadDecalFrame( frameAddress );
    if ( frame.mCount == 0 || frame.mClusters == 0 ) {
        return;
    }

    uint cluster = ComputeTileIndex( viewPosition, frame.mGridSize.xyz, planes, fragCoord, screenDimensions );
    if ( cluster >= frame.mClusterCount ) {
        return;
    }

    uint count = LoadClusterItemCount( frame.mClusters, kDecalMaxPerCluster, cluster );
    for ( uint slot = 0; slot < count; ++slot ) {
        uint index = LoadClusterItem( frame.mClusters, kDecalMaxPerCluster, cluster, slot );
        if ( index >= frame.mCount ) {
            continue;
        }

        // Material decals were applied through the DBuffer.
        DecalRecord decal = LoadDecalRecord( frame, index );
        if ( ( decal.mFlags & kDecalMaterialBit ) == 0 ) {
            ApplyDecal( textures, decal, receiver, channels, surface );
        }
    }
}

bool DecalBoundsContain( DecalBvhNode node, float3 position ) {
    return all( position >= node.mMin.xyz ) && all( position <= node.mMax.xyz );
}

// Rays: every decal box containing the point, from the BVH, applied in sort order ( record index ).
void ApplyDecalsAtPoint<T : IDecalTextures>( T textures, uint64_t frameAddress, DecalReceiver receiver, uint channels, inout DecalSurface surface ) {
    if ( frameAddress == 0 || channels == 0 ) {
        return;
    }

    DecalFrame frame = LoadDecalFrame( frameAddress );
    if ( frame.mCount == 0 || frame.mBvhNodes == 0 ) {
        return;
    }

    uint found[kDecalMaxPerHit];
    for ( uint i = 0; i < kDecalMaxPerHit; ++i ) {
        found[i] = kDecalInvalidTexture;
    }

    uint foundCount = 0;
    uint stack[kDecalBvhStackSize];
    uint depth = 0;
    stack[depth++] = 0;
    uint indicesOffset = frame.mBvhNodes * sizeof( DecalBvhNode );

    while ( depth > 0 ) {
        DecalBvhNode node = LoadBufferValue<DecalBvhNode>( frame.mBvh, stack[--depth] * sizeof( DecalBvhNode ) );
        if ( !DecalBoundsContain( node, receiver.mPosition ) ) {
            continue;
        }

        uint first = asuint( node.mMin.w );
        uint leafCount = asuint( node.mMax.w );
        if ( leafCount == 0 ) {
            if ( depth + 2 <= kDecalBvhStackSize ) {
                stack[depth++] = first;
                stack[depth++] = first + 1;
            }
            continue;
        }

        for ( uint leaf = 0; leaf < leafCount; ++leaf ) {
            uint index = LoadBufferValue<uint>( frame.mBvh, indicesOffset + ( first + leaf ) * sizeof( uint ) );
            // Keep the lowest indices ( first in sort order ), sorted by insertion.
            uint slot = min( foundCount, kDecalMaxPerHit - 1 );
            if ( foundCount == kDecalMaxPerHit && index > found[slot] ) {
                continue;
            }

            while ( slot > 0 && found[slot - 1] > index ) {
                found[slot] = found[slot - 1];
                --slot;
            }

            found[slot] = index;
            foundCount = min( foundCount + 1, kDecalMaxPerHit );
        }
    }

    for ( uint i = 0; i < foundCount; ++i ) {
        if ( found[i] < frame.mCount ) {
            ApplyDecal( textures, LoadDecalRecord( frame, found[i] ), receiver, channels, surface );
        }
    }
}

// A surface's starting values, before any decal.
DecalSurface MakeDecalSurface( float3 baseColor, float roughness, float metallic, float3 normal ) {
    DecalSurface surface;
    surface.mBaseColor = baseColor;
    surface.mRoughness = roughness;
    surface.mMetallic = metallic;
    surface.mOcclusion = 1.0;
    surface.mEmission = float3( 0.0 );
    surface.mNormal = normal;
    return surface;
}
