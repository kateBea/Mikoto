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

// Lights the points of the strands a view draws ( HairModule ), once each: far-field scattering ( base/HairShading ) for
// the lights that reach a point, times their shadow maps and the clouds' shadows, plus ambient light through the hair
// itself. Hair has many times more pixels on top of each other than points, and changes slowly along a strand.

#include "base/AmbientLight.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Clouds_Shadow.slang"
#include "base/DeferredSurface.slang"
#include "base/HairShading.slang"
#include "base/Hair_Types.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/TerrainLighting_Helpers.slang"

struct HairShadeParameters {
    uint64_t mPositions;
    uint64_t mGrooms;
    uint64_t mDensity;
    uint64_t mCamera;
    uint64_t mShadows;
    uint64_t mLooks;
    uint64_t mLight;
    uint mGroom;
    uint mStrands;// of the groom, or its cards; the addresses above start at their first point
    uint mPoints; // along each
    uint mCount;  // points of the drawn ones
    uint mStride;
    uint mFirstLight;
    uint mShadowRecords;
    uint mDispatchWidth;
    uint mIrradiance;// the environment's cube, or kNoTexture
    uint mSampler;
    float mEnvironmentIntensity;
};
MKT_DECLARE_PUSH_CONSTANT( HairShadeParameters, parameters );

// Point and spot lights keep only the strand nearest to them. Hair looks at their maps from this far
// ahead, in metres, so its outer strands don't shadow each other as a wall would; what is inside the
// hair is dimmed by its density.
static const float kSelfShadowDistance = 0.04;
static const float kRootDarkening = 0.35;// ambient lost at the root, where the hair is densest
static const uint kNoTexture = 0xffffffffu;
static const float kViewMargin = 1.2;    // of the screen, for segments that reach into it

float3 LoadHairPosition( uint point ) {
    return LoadBufferValue<float4>( parameters.mPositions, point * sizeof( float4 ) ).xyz;
}

[shader( "compute" )]
[numthreads( kHairGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = HairDispatchIndex( thread, parameters.mDispatchWidth );

    if ( index >= parameters.mCount ) {
        return;
    }

    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, parameters.mGroom );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint points = parameters.mPoints;
    uint point = index % points;
    uint first = uint( ( uint64_t( index / points ) * parameters.mStride ) % uint64_t( parameters.mStrands ) ) * points;
    float3 world = LoadHairPosition( first + point );
    float3 viewPosition = mul( camera.mViewMatrix, float4( world, 1.0 ) ).xyz;
    float4 clip = mul( camera.mProjection, float4( viewPosition, 1.0 ) );
    float3 radiance = float3( 0.0 );

    if ( clip.w > 0.0 && all( abs( clip.xy ) <= kViewMargin * clip.w ) ) {
        float3 tangent = normalize( LoadHairPosition( first + min( point + 1, points - 1 ) ) - LoadHairPosition( first + ( point > 0 ? point - 1 : 0 ) ) + 1e-9 );
        float3 view = normalize( camera.mViewPosition.xyz - world );
        float3 normal = normalize( view - tangent * dot( tangent, view ) + 1e-6 );
        float2 uv = saturate( float2( clip.x, -clip.y ) / clip.w * 0.5 + 0.5 );
        float4 pixel = float4( min( uv * camera.mScreenDimensions.xy, camera.mScreenDimensions.xy - 1.0 ) + 0.5, clip.z / clip.w, 1.0 );

        HairLook look = UnpackHairLook( LoadBufferValue<uint2>( parameters.mLooks, ( first + point ) * sizeof( uint2 ) ) );
        float eta = groom.mAbsorption.w;
        HairAttenuation attenuation = GetHairAttenuation( look.mColor, eta );
        LightIterator lights = GetLights( camera, viewPosition, pixel );
        LightInfo light;

        while ( GetNextLight( lights, world, light ) ) {
            IncomingLight arriving = GetIncomingLight( light, camera, world );
            float3 l = arriving.mDirection;
            float3 receiver = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? world : world + l * kSelfShadowDistance;
            float3 incoming = arriving.mIlluminance *
                GetLightShadow( parameters.mShadows, parameters.mShadowRecords, light, receiver, normal, -viewPosition.z, pixel.xyz, GrassContact::eNone );

            if ( any( incoming > 0.0 ) ) {
                float crossings = GetHairCrossings( parameters.mDensity, groom, world, l, kHairUnbounded );
                radiance += incoming * HairShading( tangent, l, view, look.mColor, eta, look.mLongitudinalRoughness, groom.mRoughness.z, attenuation, crossings );
            }
        }

        // Ambient: irradiance about the view-facing normal, through the hair above the fibre.
        if ( parameters.mIrradiance != kNoTexture ) {
            float3 skyNormal = normalize( float3( normal.x, abs( normal.y ) + 0.35, normal.z ) );
            float3 irradiance = terrainEnvironments[parameters.mIrradiance].SampleLevel( terrainSamplers[parameters.mSampler], skyNormal, 0 ).rgb;
            float3 ambient = GetAmbientLight( camera.mAmbientLight, world, skyNormal, irradiance * parameters.mEnvironmentIntensity );
            float3 occlusion = HairShadowTransmittance( parameters.mDensity, groom, world, skyNormal );
            float root = lerp( 1.0 - kRootDarkening, 1.0, float( point ) / float( points - 1 ) );
            radiance += sqrt( look.mColor ) * ambient * occlusion * root;
        }
    }

    StoreBufferValue<uint>( parameters.mLight, ( parameters.mFirstLight + index ) * sizeof( uint ), PackSurfaceEmission( max( radiance, 0.0 ) ) );
}
