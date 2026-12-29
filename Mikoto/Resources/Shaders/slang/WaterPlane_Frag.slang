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

// Combine water reflection, transmission, absorption, foam and direct lighting. Scene depth
// locates the underwater path; atmosphere/fog attenuate the final surface radiance toward the
// camera.

#include "base/Weather.slang"
#include "base/AmbientLight.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/SceneLights.slang"
#include "base/AreaLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/AirLight.slang"
#include "base/FogShadow.slang"
#include "base/LightInfo.slang"
#include "base/NormalMap_Helpers.slang"
#include "base/Tonemap_Helpers.slang"
#include "base/Water_Helpers.slang"
#include "base/WaterNormal_Helpers.slang"
#include "base/WaterScreenSpace_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( WaterParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D )
textures;
MKT_DECLARE_TEXTURE_SRV( TextureCube )
texturesCube;
MKT_DECLARE_SAMPLERS samplers;

#include "base/MediumLighting_Helpers.slang"
#include "base/WaterMedium_Helpers.slang"
#include "base/WaterRefraction_Helpers.slang"
#include "base/WaterRefractionFrame_Helpers.slang"
#include "base/WaterRefractionLayer_Helpers.slang"
#include "base/ReflectionProbe_Helpers.slang"
#include "base/WaterDry_Helpers.slang"
#include "base/WaterRiver_Helpers.slang"

static const float kWaterFreshFoamGain = 4.0;     // How soon a folding crest counts as fresh foam.
static const float2 kWaterFoamAge = float2( .72, 1.0 );// How dense and bright old and fresh foam are.
static const float3 kWaterFoamColor = float3( .92, .96, 1.0 );
static const float kWaterContactFoam = .4;        // Around things in the water foam stays in patches, never a solid band.
static const float kWaterCrestFocus = 4.0;        // How closely crest light keeps to the sun's direction.
static const float2 kWaterCausticRange = float2( -.6, 2.0 );

// Reflections of what is on the screen.
static const float kReflectionFootprint = 2.5;// Pixels: smaller ripples spread the rays instead of tilting them.
static const float kReflectionSharpSlope = .002;// Ripples that spread the rays by less than this get a single one.
static const float2 kReflectionFaint = float2( .022, .03 );// Water reflecting less than this shows its surroundings only.
static const uint kReflectionSharpSteps = 32;
static const uint kReflectionRaySteps = 12;
static const uint kReflectionRayCount = 3;
static const float2 kReflectionRays[kReflectionRayCount] = {// Evenly around the mean, in standard deviations.
    float2( 1, 0 ),
    float2( -.5, .866 ),
    float2( -.5, -.866 ),
};

static const float kWaterDebugSlope = .5;         // The slope a debug view shows fully bright.

// WaterDebugView.
static const uint kWaterDebugHeight = 1;
static const uint kWaterDebugSlopes = 2;
static const uint kWaterDebugFoam = 3;
static const uint kWaterDebugCascades = 4;

// Copied/adapted from the engine's PBR equations. Water and glass have no metallic
// lobe: F0 comes from the air/material IOR ratio, not hardcoded 4% reflectance.

float WaterFresnel( float cosine, float f0 ) {
    return f0 + ( 1 - f0 ) * pow( 1 - saturate( cosine ), 5.0 );
}

// Evaluate the water interface BRDF for one incident light direction. Fresnel splits reflected
// energy from the body contribution while GGX controls the specular highlight.
float3 WaterDirect( float3 n, float3 v, float3 l, float3 radiance,
    float3 tint, float2 alpha, float3 frameX, float3 frameZ, float f0, float transmission ) {
    float nl = saturate( dot( n, l ) );
    float nv = max( dot( n, v ), 0.001 );
    float3 halfVector = l + v;
    float3 h = halfVector * rsqrt( max( dot( halfVector, halfVector ), 1e-10 ) );
    float nh = saturate( dot( n, h ) );
    // A diagonal anisotropic GGX lobe retains different unresolved X/Z slope
    // energies. Isotropic prefiltered environment/LTC assets use the mean below.
    // D and Smith G1 follow the Trowbridge-Reitz formulation in PBRT 4e, 9.6.
    // https://www.pbr-book.org/4ed/Reflection_Models/Roughness_Using_Microfacet_Theory
    float2 halfSlope = float2( dot( h, frameX ), dot( h, frameZ ) ) / alpha;
    float denominator = dot( halfSlope, halfSlope ) + nh * nh;
    float distribution = 1 / max( PI_Value * alpha.x * alpha.y * denominator * denominator, 1e-10 );
    float2 lightSlope = alpha * float2( dot( l, frameX ), dot( l, frameZ ) );
    float2 viewSlope = alpha * float2( dot( v, frameX ), dot( v, frameZ ) );
    float maskingL = 2 * nl / max( nl + sqrt( nl * nl + dot( lightSlope, lightSlope ) ), 1e-6 );
    float maskingV = 2 * nv / ( nv + sqrt( nv * nv + dot( viewSlope, viewSlope ) ) );
    float fresnel = WaterFresnel( dot( v, h ), f0 );
    float specular = fresnel * maskingL * maskingV * distribution / max( 4 * nl * nv, 1e-6 );
    float3 body = ( 1 - fresnel ) * ( 1 - transmission ) * tint / 3.14159265;
    return radiance * nl * ( body + specular );
}

// Find a depth-valid refracted background sample and estimate its underwater path length.
// Both ordinary transmission and screen-ray hits use the same foreground-safe filtering.
float3 WaterTransmission( WaterVaryings input, CameraInfo camera, WaterSurface surface,
    float3 normal, float roughness, inout float pathLength, out float depthBelow,
    out float3 bottom, out float shoreGap ) {
    depthBelow = surface.mBounds.z;
    bottom = input.mWorldPosition - WaterUp( surface ) * depthBelow;
    shoreGap = 1e20;
    if ( parameters.mSceneColor == 0xffffffffu ) {
        return float3( .12, .17, .22 );
    }
    Texture2D background = textures[parameters.mSceneColor];
    Texture2D depth = textures[parameters.mSceneDepth];
    uint width;
    uint height;
    background.GetDimensions( width, height );
    uint2 dimensions = uint2( width, height );
    float2 originalUv = input.mPosition.xy / float2( dimensions );
    float3 relative = input.mWorldPosition - camera.mViewPosition.xyz;
    float waterViewDepth = -mul( ( float3x3 )camera.mViewMatrix, relative ).z;
    WaterRefractionSample original = WaterSampleRefraction( background, depth, camera, surface, originalUv, dimensions, waterViewDepth );
    shoreGap = original.mGap;
    if ( original.mBottomCoverage > 0 ) {
        bottom = original.mBottom;
        depthBelow = max( dot( input.mWorldPosition - bottom, WaterUp( surface ) ), 0.0 );
    }

    // Attenuate from the undisplaced water-to-bottom depth BEFORE checking the
    // target. Testing the full offset first dilates foreground silhouettes even
    // when the shallow-water offset would never have reached that character.
    float2 distortion = WaterRefractionOffset( camera, surface, normal, depthBelow );
    float2 uv;
    WaterRefractionSample sample = WaterResolveRefraction( background, depth, camera, surface,
        originalUv, distortion, dimensions, waterViewDepth, original, uv );
    if ( sample.mBottomCoverage > 0 ) {
        bottom = sample.mBottom;
        depthBelow = max( dot( input.mWorldPosition - bottom, WaterUp( surface ) ), 0.0 );
    }
    if ( ( surface.mGeometry.w & kWaterDepthRefraction ) != 0 ) {
        bool validBottom = sample.mBottomCoverage > 0 || original.mBottomCoverage > 0;
        pathLength = validBottom ? min( length( bottom - input.mWorldPosition ), surface.mBounds.z * 5 ) : surface.mBounds.z;
    }

    float3 result = sample.mRadiance;
    float total = sample.mCoverage > 0 ? 1 : 0;
    float blur = roughness * roughness * kWaterRefractionBlurPixels;
    // One bilinear footprint already filters subpixel roughness. Wider footprints
    // retain the centre and reject foreground separately for each additional tap.
    if ( blur > .5 ) {
        for ( uint tap = 0; tap < kWaterRefractionTapCount; ++tap ) {
            float2 delta = tap < 2 ? float2( ( tap == 0 ? 1 : -1 ) * blur, 0 ) : float2( 0, ( tap == 2 ? 1 : -1 ) * blur );
            WaterRefractionSample filtered = WaterSampleRefraction( background, depth, camera, surface,
                uv + delta / float2( dimensions ), dimensions, waterViewDepth );
            result += filtered.mRadiance * filtered.mCoverage;
            total += filtered.mCoverage;
        }
    }
    return total > 0 ? result / total : float3( .12, .17, .22 );
}

// Cords (2007) separates the parts of objects on either side of the water:
// https://doi.org/10.2312/PE/vriphys/vriphys07/059-068
// Our adaptation tests a screen-depth hit against the outgoing hemisphere instead
// of rendering virtual-eye refraction maps. Hidden/off-screen surfaces still need
// another representation; never interpret an unrelated foreground sample as a hit.
bool GetWaterSceneHit( WaterVaryings input, CameraInfo camera, WaterSurface surface,
    float3 normal, float3 direction, float hemisphere, uint steps, float phase, out WaterScreenHit hit, out float3 world ) {
    hit = ( WaterScreenHit )0;
    world = input.mWorldPosition;
    if ( parameters.mSceneColor == 0xffffffffu || parameters.mSceneDepth == 0xffffffffu ) {
        return false;
    }
    float3 originView = mul( ( float3x3 )camera.mViewMatrix, input.mWorldPosition - camera.mViewPosition.xyz );
    float3 directionView = mul( ( float3x3 )camera.mViewMatrix, direction );
    if ( !TraceWaterScreen( textures[parameters.mSceneDepth], camera, originView, directionView,
             surface.mScreenSpace.x, surface.mScreenSpace.y, steps, phase, hit ) ) {
        return false;
    }
    world = camera.mViewPosition.xyz + mul( transpose( ( float3x3 )camera.mViewMatrix ), hit.mViewPosition );
    return hemisphere * dot( world - input.mWorldPosition, normal ) >= -surface.mScreenSpace.y;
}

// Reflection probe cubes come from the same bindless cube array as the sky's.
struct WaterProbeCubes : IReflectionProbeCubes {
    SamplerState mSampler;

    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return texturesCube[NonUniformResourceIndex( cube )].SampleLevel( mSampler, direction, lod ).rgb;
    }
};

// The reflection probes around the water surface being shaded.
ReflectionProbeSet GetWaterProbes( CameraInfo camera, WaterVaryings input ) {
    return GetPixelReflectionProbes( camera, mul( camera.mViewMatrix, float4( input.mWorldPosition, 1 ) ).xyz, input.mPosition );
}

// The environment along @p direction seen from @p position: the reflection probes around it take
// their share first ( at their own intensity ), the sky cube the rest.
float3 WaterEnvironmentRadiance( float3 position, ReflectionProbeSet probes, float3 direction, float roughness ) {
    if ( parameters.mEnvironment == 0xffffffffu ) {
        return 0;
    }
    SamplerState sampler = samplers[parameters.mSampler];
    WaterProbeCubes cubes = { sampler };
    float remaining;
    float3 radiance = EvaluateReflectionProbes( cubes, probes, position, direction, roughness, remaining );
    if ( remaining <= kReflectionProbeMinWeight ) {
        return radiance;
    }
    uint width;
    uint height;
    uint levels;
    TextureCube environment = texturesCube[parameters.mEnvironment];
    environment.GetDimensions( 0, width, height, levels );
    return radiance + remaining * parameters.mEnvironmentScale * environment.SampleLevel( sampler, direction, roughness * ( levels - 1 ) ).rgb;
}

float3 WaterRefractedSky( float3 position, float3 direction, CameraInfo camera, ReflectionProbeSet probes, float roughness ) {
    float3 fallback = WaterEnvironmentRadiance( position, probes, direction, roughness );
    if ( parameters.mSceneColor == 0xffffffffu || parameters.mSceneDepth == 0xffffffffu || camera.mProjection[3][3] != 0 ) {
        return fallback;
    }
    float3 viewDirection = mul( ( float3x3 )camera.mViewMatrix, direction );
    if ( viewDirection.z >= 0 ) {
        return fallback;
    }
    float2 uv = WaterScreenUv( mul( camera.mProjection, float4( viewDirection, 0 ) ) );
    if ( !WaterScreenInside( uv ) ) {
        return fallback;
    }
    uint width;
    uint height;
    textures[parameters.mSceneDepth].GetDimensions( width, height );
    // At infinity the refracted direction can reuse the rendered sky/clouds.
    // Accept only clear-depth pixels; finite geometry needs an actual ray hit,
    // otherwise this lookup would paste foreground silhouettes into the sky.
    float raw = textures[parameters.mSceneDepth].Load( int3( int2( uv * float2( width, height ) ), 0 ) ).r;
    if ( raw >= 1 ) {
        return textures[parameters.mSceneColor].SampleLevel( samplers[parameters.mScreenSampler], uv, 0 ).rgb;
    }
    return fallback;
}

// A river has no plane of its own: around a pixel it is a level one at the water's height there. Near
// its ends it takes on the look of the water it starts or ends in.
WaterSurface GetRiverSurface( BufferReference<WaterSurface> surfaces, WaterSurface surface, WaterVaryings input ) {
    surface.mWorld[0][3] = 0;
    surface.mWorld[1][3] = input.mWorldPosition.y;
    surface.mWorld[2][3] = 0;
    surface.mWorldToLocal = surface.mWorld;
    surface.mWorldToLocal[1][3] = -input.mWorldPosition.y;
    surface.mGeometry.w |= kWaterUnbounded;

    for ( uint end = 0; end < 2; ++end ) {
        uint record = surface.mRiverGrid[2 + end];
        float share = input.mJoin[end];

        if ( record == 0xffffffffu || share <= 0 ) {
            continue;
        }

        WaterSurface other = surfaces[record];
        surface.mColorRoughness = lerp( surface.mColorRoughness, other.mColorRoughness, share );
        // Absorption mixes, not the colour it leaves.
        surface.mAttenuation = float4( exp( -lerp( WaterAbsorption( surface ), WaterAbsorption( other ), share ) ), 1 );
        surface.mOptics = lerp( surface.mOptics, other.mOptics, share );
        surface.mScattering = lerp( surface.mScattering, other.mScattering, share );
        surface.mCaustics = lerp( surface.mCaustics, other.mCaustics, share );
        surface.mLook.x = lerp( surface.mLook.x, other.mLook.x, share );
    }

    return surface;
}

// The ripples of the water a river ends in, coming in over its own.
void JoinRiverTangents( BufferReference<WaterSurface> surfaces, WaterSurface surface, WaterVaryings input, float2 restDx, float2 restDy,
    inout float3 tangentX, inout float3 tangentZ, inout float3 slopeVariance ) {
    for ( uint end = 0; end < 2; ++end ) {
        uint record = surface.mRiverGrid[2 + end];
        float share = input.mJoin[end];

        if ( record == 0xffffffffu || share <= 0 ) {
            continue;
        }

        WaterSurface other = surfaces[record];
        float2 rest = mul( other.mWorldToLocal, float4( input.mWorldPosition, 1 ) ).xz;
        float3 tx;
        float3 tz;
        float3 variance;
        float foam;

        if ( other.mSimulation.z == kWaterSimulationFft ) {
            GetWaterFftNormalTangents( other, parameters.mFftGradients, rest, restDx, restDy, tx, tz, variance, foam );
        }
        else {
            GetWaterWaveNormalTangents( other, parameters.mWaves, rest, restDx, restDy, tx, tz, variance );
        }

        float weight = WaterWaveWeight( other, rest );
        tangentX = lerp( tangentX, float3( 1, 0, 0 ) + ( tx - float3( 1, 0, 0 ) ) * weight, share );
        tangentZ = lerp( tangentZ, float3( 0, 0, 1 ) + ( tz - float3( 0, 0, 1 ) ) * weight, share );
        slopeVariance = lerp( slopeVariance, variance, share );
    }
}

// The slopes of the ripples over a footprint: tangents of what is larger, and the variance of what isn't.
void GetRippleTangents( BufferReference<WaterSurface> surfaces, WaterSurface surface, WaterVaryings input, float2 restDx, float2 restDy,
    out float3 tangentX, out float3 tangentZ, out float3 slopeVariance, inout float seaFoam ) {
    if ( ( surface.mGeometry.w & kWaterRiver ) != 0 ) {
        GetRiverNormalTangents( surface, input.mRestPosition, input.mFlow.xy, restDx, restDy, tangentX, tangentZ, slopeVariance );
        JoinRiverTangents( surfaces, surface, input, restDx, restDy, tangentX, tangentZ, slopeVariance );
    }
    else if ( surface.mSimulation.z == kWaterSimulationFft ) {
        GetWaterFftNormalTangents( surface, parameters.mFftGradients, input.mRestPosition,
            restDx, restDy, tangentX, tangentZ, slopeVariance, seaFoam );
    }
    else {
        GetWaterWaveNormalTangents( surface, parameters.mWaves, input.mRestPosition,
            restDx, restDy, tangentX, tangentZ, slopeVariance );
    }
}

// The directions in which slopes vary the most and the least, and by how much.
struct WaterSlopeFrame {
    float3 mAxisX;
    float3 mAxisZ;
    float2 mVariance;
};

// Diagonalizes the positive-semidefinite covariance of slopes ( X, Z and mixed ), and turns the
// tangent frame to its principal directions, including rotated/nonuniformly scaled water.
WaterSlopeFrame GetSlopeFrame( float3 variance, float3 tangent, float3 normal ) {
    float angle = .5 * atan2( 2 * variance.z, variance.x - variance.y );
    float separation = length( float2( variance.x - variance.y, 2 * variance.z ) );
    float3 axisX = tangent - normal * dot( normal, tangent );
    axisX *= rsqrt( max( dot( axisX, axisX ), 1e-10 ) );
    float3 axisZ = cross( axisX, normal );

    WaterSlopeFrame frame;
    frame.mAxisX = cos( angle ) * axisX + sin( angle ) * axisZ;
    frame.mAxisZ = -sin( angle ) * axisX + cos( angle ) * axisZ;
    frame.mVariance = max( .5 * float2( variance.x + variance.y + separation, variance.x + variance.y - separation ), 0 );
    return frame;
}

// Sunlight that enters the back of a crest and leaves it towards the viewer, coloured by the water it
// crossed: strongest where the crest is high and the viewer looks into the sun ( after Ang et al.,
// "The Technical Art of Sea of Thieves", SIGGRAPH 2018 ).
float3 GetWaterCrestLight( WaterSurface surface, float3 position, float3 n, float3 v, float3 l, float3 radiance ) {
    float height = -WaterDepth( surface, position );
    float wave = max( surface.mLook.w, .05 );
    float crest = saturate( height / wave );
    float through = pow( saturate( dot( l, -v ) ), kWaterCrestFocus ) * pow( .5 - .5 * dot( l, n ), 3 );
    float3 extinction = WaterExtinction( surface );
    // The thinner the crest, the less of the light is lost on the way.
    float3 colour = surface.mScattering.rgb / max( extinction, 1e-4 ) * exp( -extinction * wave * ( 1 - .5 * crest ) );
    return radiance * colour * crest * through * surface.mLook.x;
}

float3 GetWaterDebugColor( WaterSurface surface, WaterVaryings input, float3 tangentX, float3 tangentZ, float foam, float2 restDx, float2 restDy ) {
    uint view = uint( surface.mLook.z );

    if ( view == kWaterDebugHeight ) {
        float height = -WaterDepth( surface, input.mWorldPosition ) / max( surface.mLook.w, .05 );
        return height > 0 ? lerp( float3( .5 ), float3( 1, .35, .1 ), saturate( height ) ) : lerp( float3( .5 ), float3( .05, .2, 1 ), saturate( -height ) );
    }

    if ( view == kWaterDebugSlopes ) {
        return float3( .5 + .5 * clamp( float2( tangentX.y, tangentZ.y ) / kWaterDebugSlope, -1, 1 ), .5 );
    }

    if ( view == kWaterDebugFoam ) {
        return float3( foam );
    }

    float3 color = 0;

    for ( uint cascade = 0; cascade < uint( surface.mFft.w ); ++cascade ) {
        WaterSurface band = surface;
        band.mFft.x = surface.mFft[cascade];
        band.mSimulation.w += cascade * kWaterFftSampleCount;
        float3 tx;
        float3 tz;
        float3 variance;
        float bandFoam;
        GetWaterFftCascadeNormalTangents( band, parameters.mFftGradients, input.mRestPosition, restDx, restDy, tx, tz, variance, bandFoam );
        color[cascade] = saturate( length( float2( tx.y, tz.y ) ) / kWaterDebugSlope );
    }

    return color;
}

[shader( "fragment" )]
float4 main( WaterVaryings input ) : SV_Target0 {
    BufferReference<WaterSurface> surfaces = ( BufferReference<WaterSurface> )parameters.mSurfaces;
    WaterSurface surface = surfaces[parameters.mSurface];
    BufferReference<CameraInfo> cameras = ( BufferReference<CameraInfo> )parameters.mCamera;
    CameraInfo camera = cameras[0];

    if ( surface.mDryRange.x > 0 && IsWaterDry( surface, input.mWorldPosition ) ) {
        discard;
    }

    bool isRiver = ( surface.mGeometry.w & kWaterRiver ) != 0;

    if ( isRiver ) {
        surface = GetRiverSurface( surfaces, surface, input );
    }

    float3 v = camera.mProjection[3][3] != 0
        ? mul( transpose( ( float3x3 )camera.mViewMatrix ), float3( 0, 0, 1 ) )
        : normalize( camera.mViewPosition.xyz - input.mWorldPosition );
    // Per-pixel tangents follow the displaced surface, independent of mesh density.
    float3 tangentX;
    float3 tangentZ;
    float2 restDx = ddx( input.mRestPosition );
    float2 restDy = ddy( input.mRestPosition );
    float3 slopeVariance;
    float seaFoam = 0;
    GetRippleTangents( surfaces, surface, input, restDx, restDy, tangentX, tangentZ, slopeVariance, seaFoam );
    float3 rippleX = tangentX;
    float3 rippleZ = tangentZ;
    // Suppress water over exposed terrain and attenuate waves toward shallow water. Coast-field
    // gradients also modify the displaced tangents near shore.
    float bedDepth = WaterBedDepth( surface, input.mRestPosition );
    // Without a terrain that was carved for it, a river's bed is the one its settings give.
    bedDepth = isRiver ? min( bedDepth, input.mFlow.w ) : bedDepth;
    clip( bedDepth + .05 );
    float weight = isRiver ? smoothstep( 0, kRiverRippleDepth, bedDepth ) : WaterWaveWeight( surface, input.mRestPosition );
    float2 step = surface.mCoastPatch.zw * .25;
    if ( isRiver ) {
        // The river's own slope carries its ripples.
        tangentX = float3( 1, 0, 0 ) + ( tangentX - float3( 1, 0, 0 ) ) * weight + float3( 0, input.mPlace.x, 0 );
        tangentZ = float3( 0, 0, 1 ) + ( tangentZ - float3( 0, 0, 1 ) ) * weight + float3( 0, input.mPlace.y, 0 );
    }
    else {
        float2 gradient = float2(
                              WaterWaveWeight( surface, input.mRestPosition + float2( step.x, 0 ) ) - WaterWaveWeight( surface, input.mRestPosition - float2( step.x, 0 ) ),
                              WaterWaveWeight( surface, input.mRestPosition + float2( 0, step.y ) ) - WaterWaveWeight( surface, input.mRestPosition - float2( 0, step.y ) ) ) /
                          ( 2 * step );
        float3 displacement;
        if ( surface.mSimulation.z == kWaterSimulationFft ) {
            displacement = GetWaterFftDisplacement( surface, parameters.mFftDisplacement,
                input.mRestPosition, input.mMeshFootprint );
        }
        else {
            float3 unusedX;
            float3 unusedZ;
            float3 rest = float3( input.mRestPosition.x, 0, input.mRestPosition.y );
            EvaluateWater( rest, surface, parameters.mWaves, displacement, unusedX, unusedZ );
            displacement -= rest;
        }
        tangentX = float3( 1, 0, 0 ) + ( tangentX - float3( 1, 0, 0 ) ) * weight + displacement * gradient.x;
        tangentZ = float3( 0, 0, 1 ) + ( tangentZ - float3( 0, 0, 1 ) ) * weight + displacement * gradient.y;
        tangentX.y += ( WaterInteractionHeight( surface, input.mRestPosition + float2( step.x, 0 ) ) -
            WaterInteractionHeight( surface, input.mRestPosition - float2( step.x, 0 ) ) ) / ( 2 * step.x );
        tangentZ.y += ( WaterInteractionHeight( surface, input.mRestPosition + float2( 0, step.y ) ) -
            WaterInteractionHeight( surface, input.mRestPosition - float2( 0, step.y ) ) ) / ( 2 * step.y );
    }

    // Texture normals add optional high-frequency art direction; FFT/local waves
    // still provide the geometric surface. Samples use the physical rest plane.
    if ( surface.mArtTextures.y != 0xffffffffu ) {
        float2 axisScale = float2( length( mul( ( float3x3 )surface.mWorld, float3( 1, 0, 0 ) ) ),
            length( mul( ( float3x3 )surface.mWorld, float3( 0, 0, 1 ) ) ) );
        float2 metres = input.mRestPosition * axisScale;
        float2 uv = ( metres - surface.mArtScroll.xy * surface.mBounds.w ) * surface.mArtSettings.z;
        float3 detail = UnpackNormal( textures[surface.mArtTextures.y].Sample( samplers[surface.mArtTextures.z], uv ).xy );
        float verticalScale = length( mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) ) );
        // A tangent normal's XY is the negative height gradient. Convert that
        // world-space tilt back to local derivatives under nonuniform actor scale.
        float2 slope = -detail.xy / max( detail.z, .2 ) * surface.mArtSettings.w * axisScale / max( verticalScale, .0001 );
        tangentX.y += slope.x;
        tangentZ.y += slope.y;
    }

    // Rings from rain, while they are larger than a pixel.
    if ( camera.mWeather != 0 ) {
        WeatherFrame weather = LoadBufferValue<WeatherFrame>( camera.mWeather, 0 );
        float rain = GetWeatherAt( weather, input.mWorldPosition ).mRain;
        float seen = saturate( 1.0 - GetWeatherFootprint( length( camera.mViewPosition.xyz - input.mWorldPosition ) ) / 0.03 );

        if ( rain > 0.0 && seen > 0.0 ) {
            float2 rings = GetRingSlope( input.mWorldPosition.xz, weather.mTime, rain * GetShelter( weather, input.mWorldPosition, float3( 0.0, 1.0, 0.0 ) ) ) * seen;
            tangentX.y += rings.x;
            tangentZ.y += rings.y;
        }
    }
    float3 worldX = mul( ( float3x3 )surface.mWorld, tangentX );
    float3 worldZ = mul( ( float3x3 )surface.mWorld, tangentZ );
    float3 n = cross( worldZ, worldX );
    n *= rsqrt( max( dot( n, n ), 1e-20 ) );
    // Wave-scale filtering above removes only unresolved frequencies. The old
    // fixed 0.5..6 local-unit fade erased long waves and made a visible flat band
    // across large water planes, regardless of FFT patch length or entity scale.
    float footprint = max( length( restDx ), length( restDy ) );

    // The displaced mesh determines the air/water interface side. Bump detail
    // may tilt away at grazing angles, but must not switch the IOR ratio or
    // manufacture total internal reflection as its filtering level changes.
    bool underside = IsWaterUnderside( ddx( input.mWorldPosition ), ddy( input.mWorldPosition ), WaterUp( surface ), v );
    n = GetWaterFacingNormal( n, v, underside );

    // The determinant measures horizontal area compression: 1 is flat water,
    // smaller values mark compressed crests. This is instant whitecap coverage,
    // not a persistent foam simulation. Sine-only waves have determinant 1.
    float jacobian = tangentX.x * tangentZ.z - tangentX.z * tangentZ.x;
    float crest = pow( saturate( 1 - jacobian ), 4 );
    // Foam that lasts replaces it: fresh and dense where a crest folds now, thinner the older it is.
    bool lasts = ( surface.mGeometry.w & kWaterSeaFoam ) != 0;
    float freshness = lasts ? lerp( kWaterFoamAge.x, kWaterFoamAge.y, saturate( crest * kWaterFreshFoamGain ) ) : 1;
    float foam = 0;
    // Compute interface Fresnel and the refracted direction from the water IOR. The underside
    // flips the index ratio and may produce total internal reflection.
    float ior = surface.mOptics.x;
    float transmission = surface.mOptics.y;
    float thickness = surface.mOptics.z;
    // Account only for slope variation actually removed by normal filtering;
    // a flat field keeps its authored roughness at every distance. Convert local
    // vertical slopes to world slope units before adapting the full covariance to
    // anisotropic GGX alpha^2 (perceptual roughness^4), rather than using a distance floor.
    float3 verticalAxis = mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) );
    float3 horizontalX = mul( ( float3x3 )surface.mWorld, float3( 1, 0, 0 ) );
    float3 horizontalZ = mul( ( float3x3 )surface.mWorld, float3( 0, 0, 1 ) );
    float verticalScaleSquared = dot( verticalAxis, verticalAxis );
    float2 horizontalScaleSquared = float2( dot( horizontalX, horizontalX ), dot( horizontalZ, horizontalZ ) );
    float3 varianceScale = verticalScaleSquared /
        max( float3( horizontalScaleSquared, sqrt( horizontalScaleSquared.x * horizontalScaleSquared.y ) ), 1e-8 ) * weight * weight;
    float roughness = surface.mColorRoughness.a;
    float alphaSquared = roughness * roughness * roughness * roughness;
    WaterSlopeFrame slopes = GetSlopeFrame( slopeVariance * varianceScale, worldX, n );
    float3 frameX = slopes.mAxisX;
    float3 frameZ = slopes.mAxisZ;
    float2 principalVariance = slopes.mVariance;
    float2 waterAlpha = sqrt( saturate( alphaSquared + principalVariance ) );
    roughness = sqrt( sqrt( .5 * dot( waterAlpha, waterAlpha ) ) );
    float3 tint = surface.mColorRoughness.rgb;
    float ratio = ( ior - 1 ) / ( ior + 1 );
    float f0 = ratio * ratio;
    float nv = max( dot( n, v ), 0.001 );
    float eta = underside ? ior : 1 / ior;
    float fresnel = WaterDielectricFresnel( saturate( dot( n, v ) ), eta );
    float3 refracted = refract( -v, n, eta );
    bool totalInternalReflection = dot( refracted, refracted ) < 1e-8;
    if ( totalInternalReflection ) {
        fresnel = 1;
    }
    float pathLength = thickness / max( abs( dot( refracted, n ) ), 0.1 );
    float depthBelow = surface.mBounds.z;
    float3 bottom = input.mWorldPosition - WaterUp( surface ) * depthBelow;
    float shoreGap = 1e20;
    float3 behind = 0;
    if ( !totalInternalReflection && transmission > 0 ) {
        // Looking up from water, refract the viewing ray into AIR. Sampling the
        // cubemap along that ray forms Snell's compressed window even when the
        // sky lies outside the original viewport. Waves distort its boundary.
        // https://graphics.unizar.es/projects/EG24Underwater/
        bool layerReady = ( surface.mGeometry.w & kWaterScreenRefraction ) != 0 &&
            all( surface.mRefractionTextures != 0xffffffffu );
        if ( !underside && layerReady ) {
            CameraInfo refractionCamera = GetWaterRefractionCamera( camera );
            behind = WaterLayerTransmission( textures[NonUniformResourceIndex( surface.mRefractionTextures.x )],
                textures[NonUniformResourceIndex( surface.mRefractionTextures.y )], refractionCamera, surface,
                input.mWorldPosition, refracted, roughness, pathLength, depthBelow, bottom, shoreGap );
        }
        else {
            // During asynchronous graph allocation, ordinary transmission remains
            // usable. Above-water refraction never traces the foreground image.
            behind = underside ? WaterRefractedSky( input.mWorldPosition, refracted, camera, GetWaterProbes( camera, input ), roughness )
                : WaterTransmission( input, camera, surface, n, roughness, pathLength, depthBelow, bottom, shoreGap );
        }
        if ( underside && ( surface.mGeometry.w & kWaterScreenRefraction ) != 0 ) {
            WaterScreenHit hit;
            float3 hitWorld;
            if ( GetWaterSceneHit( input, camera, surface, n, refracted, -1, kWaterScreenTraceSteps, 1, hit, hitWorld ) ) {
                float3 scene = textures[parameters.mSceneColor].SampleLevel( samplers[parameters.mScreenSampler], hit.mUv, 0 ).rgb;
                behind = lerp( behind, scene, hit.mConfidence );
            }
        }
    }
    float3 bedNormal = GetWaterBedNormal( ddx( bottom ), ddy( bottom ), WaterUp( surface ), length( bottom - camera.mViewPosition.xyz ) );
    if ( underside ) {
        // The refracted branch travels through air after the interface. The
        // existing medium pass integrates camera-to-interface water exactly once.
        pathLength = 0;
    }
    // Apply Beer-Lambert attenuation along the underwater path. Absorption is wavelength-
    // dependent, so the background tint changes with optical distance.
    float3 extinction = WaterExtinction( surface );
    float3 absorption = exp( -extinction * pathLength );
    if ( !underside ) {
        float coverage = lasts ? saturate( seaFoam ) * weight * surface.mOptics.w : crest * surface.mOptics.w * exp( -max( depthBelow, 0 ) * .1 );
        if ( isRiver ) {
            coverage = GetRiverFoam( surface, input.mRestPosition, input.mFlow.xy, input.mFlow.z, bedDepth, length( input.mPlace.xy ),
                input.mPlace.zw ) * ( 1 - .7 * max( input.mJoin.x, input.mJoin.y ) );
        }
        else if ( ( surface.mGeometry.w & kWaterShoreFoam ) != 0 ) {
            float shore = min( exp( -max( shoreGap, 0 ) * 2 / max( surface.mCoast.x, .01 ) ) * surface.mCoast.y, kWaterContactFoam );
            float bathymetry = saturate( 1 - max( bedDepth, 0 ) / max( surface.mCoast.x, .01 ) ) * surface.mCoast.y;
            coverage += max( shore, WaterPersistentFoam( surface, input.mRestPosition, bathymetry ) );
        }

        if ( isRiver ) {
            RiverLayers layers = GetRiverLayers( input.mRestPosition, input.mFlow.xy, surface.mBounds.w );
            foam = lerp( WaterFoam( saturate( coverage ), input.mRestPosition + layers.mFirst, surface.mBounds.w, footprint ),
                WaterFoam( saturate( coverage ), input.mRestPosition + layers.mSecond, surface.mBounds.w, footprint ), layers.mShare );
        }
        else {
            foam = WaterFoam( saturate( coverage ), input.mRestPosition, surface.mBounds.w, footprint ) * freshness;
        }
    }
    float3 mediumRadiance = 0;
    if ( surface.mArtTextures.x != 0xffffffffu ) {
        float2 metres = input.mRestPosition * float2( length( mul( ( float3x3 )surface.mWorld, float3( 1, 0, 0 ) ) ),
            length( mul( ( float3x3 )surface.mWorld, float3( 0, 0, 1 ) ) ) );
        float2 uv = ( metres - surface.mArtScroll.xy * surface.mBounds.w ) * surface.mArtSettings.x;
        float mask = textures[surface.mArtTextures.x].Sample( samplers[surface.mArtTextures.z], uv ).r;
        foam *= lerp( 1.0, pow( saturate( mask ), surface.mArtSettings.y ), surface.mArtScroll.z );
    }

    float3 causticLight = 0;

    float3 color = float3( 0 );
    float3 foamLighting = float3( 0 );
    // Accumulate direct reflection and medium illumination from the scene lights. Geometry
    // visibility and water transmittance attenuate the incident light before it contributes.
    LightIterator lights = GetLights( camera, mul( camera.mViewMatrix, float4( input.mWorldPosition, 1 ) ).xyz, input.mPosition );
    LightInfo light;
    while ( GetNextLight( lights, input.mWorldPosition, light ) ) {
        if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
            AreaSurfaceLighting area = EvaluateAreaLight( light, input.mWorldPosition, n, v,
                tint * ( 1.0 - transmission ), float3( f0 ), float3( 1.0 ), roughness );
            float3 diffuseEmission = 1;
            if ( light.mAreaEmission.x != 0xffffffffu ) {
                Texture2D source = textures[NonUniformResourceIndex( light.mAreaEmission.x )];
                SamplerState sourceSampler = samplers[NonUniformResourceIndex( light.mAreaEmission.y )];
                diffuseEmission = AreaDiffuseTexture( light, input.mWorldPosition, n, source, sourceSampler );
                area.mDiffuse *= diffuseEmission;
                area.mSpecular *= AreaSpecularTexture( light, area, roughness, source, sourceSampler );
            }
            float3 radiance = light.mDiffuse.xyz * light.mIntensity;
            color += radiance * ( area.mDiffuse + area.mSpecular );
            foamLighting += radiance * diffuseEmission * SampleAreaLight( light, input.mWorldPosition, n, v, roughness ).mIrradiance / PI_Value;
            continue;
        }
        float3 l;
        float attenuation = 1;
        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            l = normalize( -light.mDirection.xyz );
        }
        else {
            float3 delta = light.mPosition.xyz - input.mWorldPosition;
            l = delta * rsqrt( max( dot( delta, delta ), 1e-6 ) );
            // Falloff, and the cone for spots ( PunctualLighting_Helpers.slang ).
            attenuation = GetPunctualAttenuation( light, delta );
        }
        float3 visibility = MediumGeometryVisibility( light, input.mWorldPosition, camera, parameters.mShadows, parameters.mShadowCount );
        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            visibility *= GetSunTransmittance( camera, input.mWorldPosition, l );
            float3 radiance = light.mDiffuse.rgb * light.mIntensity * visibility;
            float3 entryTransmission = WaterSunTransmittance( surface, input.mWorldPosition - WaterUp( surface ) * .5 * depthBelow, l );
            if ( !underside && ( surface.mGeometry.w & kWaterUnderwaterScattering ) != 0 ) {
                mediumRadiance += surface.mScattering.rgb * radiance * entryTransmission *
                                  VolumePhaseHG( dot( v, WaterLightDirection( surface, l ) ), surface.mScattering.w ) * WaterSegmentIntegral( extinction, pathLength );
            }
            float bottomVisibility = MediumSurfaceVisibility( light, bottom, bedNormal, camera, parameters.mShadows, parameters.mShadowCount );
            causticLight += bottomVisibility * GetWaterCausticGain( surface, bottom, l,
                light.mDiffuse.rgb * light.mIntensity * GetSunTransmittance( camera, bottom, l ) );

            if ( !underside && surface.mLook.x > 0 ) {
                color += GetWaterCrestLight( surface, input.mWorldPosition, n, v, l, radiance );
            }
        }
        light.mDiffuse.rgb *= visibility;
        color += WaterDirect( n, v, l, light.mDiffuse.rgb * light.mIntensity * attenuation,
            tint, waterAlpha, frameX, frameZ, f0, transmission );
        foamLighting += light.mDiffuse.rgb * light.mIntensity * attenuation * saturate( dot( n, l ) ) / 3.14159265;
    }

    float reflectionWeight = fresnel;
    if ( parameters.mEnvironment != 0xffffffffu ) {
        SamplerState sampler = samplers[parameters.mSampler];
        float2 brdf = textures[parameters.mBrdf].SampleLevel( sampler, float2( nv, 1 - roughness ), 0 ).rg;
        float3 sky = texturesCube[parameters.mIrradiance].SampleLevel( sampler, n, 0 ).rgb * parameters.mEnvironmentScale;
        float3 ambient = GetAmbientLight( camera.mAmbientLight, input.mWorldPosition, n, sky );
        foamLighting += ambient;
        // Below the surface, preserve the dielectric critical-angle response;
        // the air-side split-sum lookup alone cannot form Snell's window.
        // The LUT integrates a Schlick approximation. Rescale its response to
        // the exact interface Fresnel, retaining roughness masking while making
        // an authored IOR of 1 transmit without a false grazing reflection.
        float schlick = WaterFresnel( nv, f0 );
        reflectionWeight = underside ? fresnel : ( f0 * brdf.x + brdf.y ) * fresnel / max( schlick, 1e-6 );
        color += ambient * tint * ( 1 - transmission ) * ( 1 - fresnel );
    }
    else {
        color += 0.15 * tint * ( 1 - transmission ) * ( 1 - fresnel );
        foamLighting += 0.15;
    }
    float3 reflectedDirection = reflect( -v, n );
    ReflectionProbeSet probes = GetWaterProbes( camera, input );
    float3 reflectedRadiance;
    if ( ( surface.mGeometry.w & kWaterDistantReflectionFilter ) != 0 && max( principalVariance.x, principalVariance.y ) > .00001 ) {
        // A bounded five-point integration filters the environment in slope space.
        // Use the authored roughness for each tap: unresolved slope variance must
        // not be counted again through the isotropic prefilter mip.
        // Bruneton et al., sections 4-5: https://anato-data.inrialpes.fr/Publications/2010/BNH10/article.pdf
        float authoredRoughness = surface.mColorRoughness.a;
        reflectedRadiance = .5 * WaterEnvironmentRadiance( input.mWorldPosition, probes, reflectedDirection, authoredRoughness );
        for ( uint axis = 0; axis < 2; ++axis ) {
            float3 direction = axis == 0 ? frameX : frameZ;
            float deviation = 2 * sqrt( principalVariance[axis] );
            for ( uint sign = 0; sign < 2; ++sign ) {
                float3 sampleNormal = normalize( n + direction * deviation * ( sign == 0 ? -1 : 1 ) );
                sampleNormal -= 2 * min( dot( sampleNormal, v ), 0.0 ) * v;
                reflectedRadiance += .125 * WaterEnvironmentRadiance( input.mWorldPosition, probes, reflect( -v, sampleNormal ), authoredRoughness );
            }
        }
    }
    else {
        reflectedRadiance = WaterEnvironmentRadiance( input.mWorldPosition, probes, reflectedDirection, roughness );
    }
    float screenReflectionWeight = 1 - smoothstep( kWaterScreenRoughFadeStart, kWaterScreenRoughFadeEnd, roughness );
    screenReflectionWeight *= smoothstep( kReflectionFaint.x, kReflectionFaint.y, reflectionWeight );
    if ( ( surface.mGeometry.w & kWaterScreenReflections ) != 0 && screenReflectionWeight > 0 ) {
        // Ripples of a pixel or two send neighboring pixels to entirely different places, and what they
        // reflect falls apart into dots. Those ripples are taken out of the normal, and the rays spread as
        // far as they tilted it.
        float2 ripples = float2( sqrt( length( restDx ) * length( restDy ) ) * kReflectionFootprint, 0 );
        float3 smoothX;
        float3 smoothZ;
        float3 smoothVariance;
        float unusedFoam = 0;
        GetRippleTangents( surfaces, surface, input, ripples.xy, ripples.yx, smoothX, smoothZ, smoothVariance, unusedFoam );
        smoothX = mul( ( float3x3 )surface.mWorld, tangentX + ( smoothX - rippleX ) * weight );
        smoothZ = mul( ( float3x3 )surface.mWorld, tangentZ + ( smoothZ - rippleZ ) * weight );
        float3 smoothNormal = GetWaterFacingNormal( normalize( cross( smoothZ, smoothX ) ), v, underside );
        WaterSlopeFrame lobe = GetSlopeFrame( smoothVariance * varianceScale, smoothX, smoothNormal );
        // The spread begins at zero, so that no line shows where one ray becomes several.
        float2 deviation = max( sqrt( lobe.mVariance ) - kReflectionSharpSlope, 0 );
        bool isSharp = deviation.x == 0;
        uint rayCount = isSharp ? 1 : kReflectionRayCount;
        uint raySteps = isSharp ? kReflectionSharpSteps : kReflectionRaySteps;
        float4 reflected = 0;// Coverage in W

        for ( uint ray = 0; ray < rayCount; ++ray ) {
            float2 slope = kReflectionRays[ray] * deviation;
            float3 rayNormal = normalize( smoothNormal + lobe.mAxisX * slope.x + lobe.mAxisZ * slope.y );
            rayNormal -= 2 * min( dot( rayNormal, v ), 0.0 ) * v;
            WaterScreenHit hit;
            float3 hitWorld;

            if ( GetWaterSceneHit( input, camera, surface, rayNormal, reflect( -v, rayNormal ), 1, raySteps,
                     float( ray + 1 ) / rayCount, hit, hitWorld ) ) {
                float3 scene = textures[parameters.mSceneColor].SampleLevel( samplers[parameters.mScreenSampler], hit.mUv, 0 ).rgb;
                scene *= underside ? exp( -extinction * hit.mDistance ) : float3( 1 );
                reflected += float4( scene, 1 ) * hit.mConfidence / rayCount;
            }
        }

        // Replace the environment contribution instead of adding a second
        // reflection. Screen radiance already contains scene lighting;
        // environment intensity belongs only to the cubemap fallback.
        // https://alextardif.com/Water.html
        reflectedRadiance = lerp( reflectedRadiance, reflectedRadiance * ( 1 - reflected.w ) + reflected.rgb, screenReflectionWeight );
    }
    color += reflectedRadiance * reflectionWeight;
    // Combine the refracted background and in-water light separately from interface reflection.
    // Total internal reflection removes the transmitted branch.
    float3 transmitted = 0;
    if ( !totalInternalReflection ) {
        if ( !underside ) {
            behind *= 1 + clamp( causticLight, kWaterCausticRange.x, kWaterCausticRange.y );
        }
        // The absorption/scattering coefficients define the transmitted colour.
        float3 transmissionTint = ( surface.mGeometry.w & kWaterDepthRefraction ) != 0 ? float3( 1 ) : tint;
        transmitted = behind * absorption * transmissionTint * transmission * ( 1 - fresnel );
        color += mediumRadiance * transmissionTint * transmission * ( 1 - fresnel );
    }
    // Foam replaces covered water with a lit, nearly white diffuse surface;
    // it does not emit light and it reduces transmission under the whitecap.
    color = lerp( color, kWaterFoamColor * freshness * foamLighting, foam );
    transmitted *= 1 - foam;
    // Below the surface there is no air in between: the water-medium pass handles that path.
    bool isUnderwater = WaterDepth( surface, camera.mViewPosition.xyz ) > 0;
    AirLight air = isUnderwater ? GetClearAir() : GetAirLight( camera, input.mPosition.xy / camera.mScreenDimensions.xy, input.mWorldPosition );
    float3 opacity = totalInternalReflection ? float3( 1 ) : 1 - absorption * transmission * ( 1 - fresnel ) * ( 1 - foam );
    color = color * air.mTransmittance + air.mRadiance * opacity + transmitted;

    // Rest-grid coordinates follow lateral motion too; fade subpixel cells.
    float2 derivative = max( fwidth( input.mGrid ), 1e-5 );
    float2 distance = abs( input.mGrid - round( input.mGrid ) ) / derivative;
    float visibility = 1 - smoothstep( 0.5, 1.5, max( derivative.x, derivative.y ) );
    if ( ( surface.mGeometry.w & 1 ) != 0 ) {
        float line = 1 - smoothstep( 0.4, 1.2, min( distance.x, distance.y ) );
        color = lerp( color, surface.mDebugPreviewColor.rgb, line * visibility );
    }
    if ( ( surface.mGeometry.w & 2 ) != 0 ) {
        float point = 1 - smoothstep( 1.8, 2.8, length( distance ) );
        color = lerp( color, surface.mDebugPreviewColor.rgb, point * visibility );
    }

    if ( surface.mLook.z > 0 ) {
        color = GetWaterDebugColor( surface, input, tangentX, tangentZ, foam, restDx, restDy );
    }

    if ( ( surface.mGeometry.w & kWaterUnbounded ) != 0 && parameters.mSceneColor != 0xffffffffu ) {
        float viewDepth = -mul( ( float3x3 )camera.mViewMatrix, input.mWorldPosition - camera.mViewPosition.xyz ).z;
        float fade = smoothstep( .75, .98, viewDepth / camera.mPlanes.y );
        float3 horizon = textures[parameters.mSceneColor].SampleLevel( samplers[parameters.mScreenSampler],
                                                            input.mPosition.xy / camera.mScreenDimensions.xy, 0 )
                             .rgb;
        color = lerp( color, horizon, fade );
    }
    // Raster water enters HDR before post effects; the path-tracing overlay
    // still targets the display image and needs its own tone mapping.
    return parameters.mToneMap < 0 ? float4( color, 1 ) : ApplyToneMapping( float4( color, 1 ), parameters.mToneMap, camera.mExposure, MakeSrgbDisplayOutput() );
}
