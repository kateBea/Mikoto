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

// Expands each particle record into a quad. The list ( sorted alpha or unsorted additive )
// gives the record per instance; the sprite record gives how to orient it:
//   camera:     in the view plane, spun by the particle rotation;
//   velocity:   the quad's height along the velocity, its width facing the camera;
//   fixed axis: in the plane normal to a world axis, spun by the rotation.
// The pivot moves the quad so that point of it sits on the particle.

#pragma once

#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "Particle.slang"

static const float kMinimumSpeed = 0.0001;
static const float kNearlyVertical = 0.99;

// Outside the clip volume.
static const float4 kDroppedPosition = float4( 2.0, 2.0, 2.0, 1.0 );

struct DrawParams {
    Pointer mRecords;
    Pointer mSprites;
    Pointer mList;
    Pointer mCamera;
    uint64_t mAppearance;
    uint mSampler;
    uint mListStride;// Bytes per list entry; the record index is its last uint.
    uint mStage;
    uint mIsAdditive;
    uint64_t mLights;// ParticleLight per record, where a sprite asks for it
};

struct VSOutput {
    float4 mPosition : SV_Position;
    float2 mLocal : TEXCOORD0;
    float4 mColor : COLOR0;
    nointerpolation float mSoftness : TEXCOORD1;
    nointerpolation uint mTextureIndex : TEXCOORD2;
    nointerpolation float mBloomIntensity : TEXCOORD3;
    nointerpolation uint mGraphIndex : TEXCOORD4;
    nointerpolation float mAge : TEXCOORD5;
    float3 mWorldPosition : TEXCOORD6;
    nointerpolation uint3 mFlipbook : TEXCOORD7;// Columns, rows, cell.
    nointerpolation uint mOtherTexture : TEXCOORD8;// The second one of light from six sides, or none.
    nointerpolation float mFire : TEXCOORD9;
    nointerpolation float3 mLight[6] : TEXCOORD10;// ParticleLight.
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

float2 Rotate( float2 value, float angle ) {
    float s;
    float c;
    sincos( angle, s, c );
    return float2( c * value.x - s * value.y, s * value.x + c * value.y );
}

[shader( "vertex" )]
VSOutput main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    static const float2 corners[kVerticesPerQuad] = { float2( -1, -1 ), float2( 1, -1 ), float2( 1, 1 ),
        float2( -1, -1 ), float2( 1, 1 ), float2( -1, 1 ) };
    VSOutput o = {};

    // Reuse the camera value for all projections in this invocation.
    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint record = LoadBufferValue<uint>( parameters.mList, instanceID * parameters.mListStride + parameters.mListStride - sizeof( uint ) );
    ParticleRenderData p = LoadBufferValue<ParticleRenderData>( parameters.mRecords, record * sizeof( ParticleRenderData ) );
    ParticleSpriteRecord sprite = LoadBufferValue<ParticleSpriteRecord>( parameters.mSprites, p.mData.y * sizeof( ParticleSpriteRecord ) );

    if ( ( parameters.mStage == kParticleStageAfterDepthOfField ) != ( sprite.mFlipbook.w != 0 ) ) {
        o.mPosition = kDroppedPosition;
        return o;
    }

    float2 corner = corners[vertexID];

    // Pivot ( 0.5, 0.5 ) is the centre; ( 0, 0 ) puts the bottom-left corner on the particle.
    float2 local = corner + 1.0 - 2.0 * sprite.mPivotSoftness.xy;
    float2 halfExtent = float2( p.mPositionSize.w * sprite.mAxisAspect.w, p.mPositionSize.w ) * 0.5;
    float3 position = p.mPositionSize.xyz;
    uint facing = sprite.mOptions.x;
    float rotation = p.mVelocityRotation.w;

    if ( facing == kParticleFacingCamera ) {
        // Offset in view space: faces a perspective or orthographic camera alike.
        float4 viewPosition = mul( camera.mViewMatrix, float4( position, 1 ) );
        viewPosition.xy += Rotate( local, rotation ) * halfExtent;
        o.mPosition = mul( camera.mProjection, viewPosition );
    }
    else {
        float3 right;
        float3 up;

        if ( facing == kParticleFacingVelocity ) {
            // Height along the velocity; the width turns towards the camera around it.
            float3 toCamera = normalize( camera.mViewPosition.xyz - position );
            float speed = length( p.mVelocityRotation.xyz );
            up = speed > kMinimumSpeed ? p.mVelocityRotation.xyz / speed : float3( 0, 1, 0 );
            right = cross( up, toCamera );
            right = length( right ) > kMinimumSpeed ? normalize( right ) : float3( 1, 0, 0 );
        }
        else {
            // Any basis of the plane normal to the axis, then the rotation spins the quad in it.
            float3 axis = sprite.mAxisAspect.xyz;
            float3 helper = abs( axis.y ) < kNearlyVertical ? float3( 0, 1, 0 ) : float3( 1, 0, 0 );
            right = normalize( cross( helper, axis ) );
            up = cross( axis, right );
            local = Rotate( local, rotation );
        }

        float3 world = position + right * local.x * halfExtent.x + up * local.y * halfExtent.y;
        o.mPosition = CameraClipPosition( float4( world, 1 ), camera );
    }

    o.mLocal = corner;
    o.mColor = p.mColor;
    o.mSoftness = sprite.mPivotSoftness.z;
    o.mTextureIndex = p.mData.x;
    o.mBloomIntensity = sprite.mPivotSoftness.w;
    o.mGraphIndex = sprite.mOptions.z;
    o.mAge = asfloat( p.mData.w );
    o.mWorldPosition = position;
    o.mFlipbook = uint3( sprite.mFlipbook.xy, p.mData.z );
    o.mOtherTexture = kInvalidParticleTextureIndex;

    if ( sprite.mSixWay.x != 0.0 && all( sprite.mTextures.xy != kInvalidParticleTextureIndex ) ) {
        ParticleLight light = LoadBufferValue<ParticleLight>( parameters.mLights, record * sizeof( ParticleLight ) );
        o.mTextureIndex = sprite.mTextures.x;
        o.mOtherTexture = sprite.mTextures.y;
        o.mFire = sprite.mSixWay.y;
        o.mLight[0] = light.mRight.rgb;
        o.mLight[1] = light.mTop.rgb;
        o.mLight[2] = light.mBack.rgb;
        o.mLight[3] = light.mLeft.rgb;
        o.mLight[4] = light.mBottom.rgb;
        o.mLight[5] = light.mFront.rgb;
    }

    return o;
}
