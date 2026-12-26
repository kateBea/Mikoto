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

// Shade the blade or imported tuft using material coverage, grass color variation and the
// lights around it. Canopy-map visibility and nearby contact shadows complement analytical
// blade self-shadowing.

#include "base/AmbientLight.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Clouds_Shadow.slang"
#include "base/Grass_Helpers.slang"
#include "base/Srgb_Helpers.slang"
#include "base/TerrainLighting_Helpers.slang"
#include "base/Weather.slang"

// Match GrassVaryings in Grass_Vert before adding pixel-only system inputs.
// Putting SV_IsFrontFace before SV_Position shifts the DXIL position register,
// so D3D12 rejects the linked pipeline even though both shaders compile alone.
[shader( "fragment" )]
float4 main( float3 world : TEXCOORD0, float3 normal : TEXCOORD1,
    float3 tangent : TEXCOORD2, float4 shape : TEXCOORD3,
    float4 position : SV_Position, bool front : SV_IsFrontFace ) : SV_Target0 {
    GrassDescription source = LoadBufferValue<GrassDescription>( parameters.mDescriptions, parameters.mTerrain * sizeof( GrassDescription ) );
    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( source.mSurface, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float height = saturate( shape.x );
    float3 albedo = GrassFlowColor( height, shape.z, source.mRootColor.rgb, source.mMidColor.rgb, source.mTipColor.rgb,
        source.mDryColor.rgb, source.mMidColor.a, source.mDryColor.a );
    if ( source.mMesh.y != 0 ) {
        float4 textureColor = float4( 1, 1, 1, 1 );
        if ( source.mMesh.z != 0xffffffffu ) {
            textureColor = terrainTextures[source.mMesh.z].Sample( terrainSamplers[surface.mControls.x], shape.yw );
            if ( source.mMesh.w != 0 ) {
                textureColor.rgb = DecodeSrgb( max( textureColor.rgb, 0 ) );
            }
        }
        if ( source.mMaterialOptions.y != 0 ) {
            clip( textureColor.a * source.mMaterialColor.a - source.mMaterialOptions.x );
        }
        // Textured plants retain their authored petal/leaf colours. Untextured
        // tufts keep the procedural root-to-tip grass colour gradient.
        albedo = lerp( albedo, float3( 1 ), source.mMaterialOptions.z ) * textureColor.rgb * source.mMaterialColor.rgb;
    }
    // Round the normal across the width without modifying the mesh silhouette.
    float angle = ( shape.y * 2 - 1 ) * 3.14159265 * source.mLighting.z * ( 1 - source.mMaterialOptions.z );
    float3 n = normalize( normal * cos( angle ) + cross( tangent, normal ) * sin( angle ) ) * ( front ? 1 : -1 );
    float3 view = GrassFlowNormalize( camera.mViewPosition.xyz - world, n );
    float3 viewPosition = mul( camera.mViewMatrix, float4( world, 1 ) ).xyz;
    float3 receiverNormal = GetReceiverNormal( world, n );

    // Blades bend under snow, which stays on their upper part.
    if ( camera.mWeather != 0 ) {
        WeatherFrame weather = LoadBufferValue<WeatherFrame>( camera.mWeather, 0 );
        float depth = GetWeatherAt( weather, world ).mSnowDepth;
        float2 ignored;
        depth = depth > 0.0 ? GetSnowDepth( weather, world, depth, ignored ) * GetShelter( weather, world, float3( 0.0, 1.0, 0.0 ) ) : 0.0;
        albedo = lerp( albedo, float3( 0.89, 0.91, 0.94 ), saturate( depth / 0.06 ) * smoothstep( 0.05, 0.6, height ) );
    }

    float3 color = 0;
    float canopyDepth = ( 1 - height ) * ( 1 - height );
    float selfShadow = saturate( asfloat( source.mControl.y ) );
    float roughness = lerp( clamp( source.mTipColor.a, .25, 1 ), 1,
        smoothstep( source.mView.y, source.mView.x, length( camera.mViewPosition.xyz - world ) ) );
    LightIterator lights = GetLights( camera, viewPosition, position );
    LightInfo light;
    while ( GetNextLight( lights, world, light ) ) {
        IncomingLight arriving = GetIncomingLight( light, camera, world );
        float3 l = arriving.mDirection;
        float diffuse = saturate( dot( n, l ) * .5 + .5 );
        float visibility = exp( -selfShadow * canopyDepth * .6 / max( abs( l.y ), .2 ) );
        float3 backLight = -l + n * .3;
        float transmission = pow( saturate( dot( view, backLight ) ), source.mLighting.y ) * source.mLighting.x * height;
        float3 halfVector = GrassFlowNormalize( l + view, n );
        float exponent = exp2( lerp( 7, 2, roughness ) );
        float sheen = .035 * ( exponent + 2 ) / ( 2 * 3.14159265 ) * pow( saturate( dot( n, halfVector ) ), exponent ) * height;
        color += arriving.mIlluminance * ( albedo * ( diffuse + transmission ) / 3.14159265 + sheen ) * visibility *
            GetLightShadow( surface.mShadowBuffer, uint( surface.mLighting.z ), light, world, receiverNormal, -viewPosition.z, position.xyz, GrassContact::eGrass );
    }
    if ( surface.mEnvironment.x != 0xffffffffu ) {
        float3 skyNormal = normalize( float3( n.x, abs( n.y ) + .35, n.z ) );
        float3 irradiance = terrainEnvironments[surface.mEnvironment.x].SampleLevel( terrainSamplers[surface.mEnvironment.z], skyNormal, 0 ).rgb;
        float3 ambient = GetAmbientLight( camera.mAmbientLight, world, skyNormal, irradiance * surface.mLighting.y );
        float ao = lerp( 1, saturate( height * 2 + .3 ), saturate( source.mRootColor.a ) );
        color += albedo * ambient * ao;
    }
    return float4( max( color, 0 ), 1 );
}
