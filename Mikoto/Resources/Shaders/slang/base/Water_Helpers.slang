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

// Wave displacement, coast/foam lookup and projected-ocean reconstruction. Surface vertices and
// fragments share these queries to keep water geometry, normals and depth effects aligned.

#pragma once
#include "Camera_Helpers.slang"
#include "Memory_Helpers.slang"
#include "TerrainGrid_Helpers.slang"
#include "WaterFFT_Helpers.slang"

// Matches WaterWaveGPU/WaterSurfaceGPU in WaterSimulationModule.cc.
struct WaterWave {
    float4 mDirectionAmplitudeFrequency;
    float4 mPhaseHorizontal;
};

struct WaterSurface {
    float4x4 mWorld;
    float4 mColorRoughness;
    float4 mAttenuation;
    float4 mOptics;
    uint4 mGeometry;
    uint4 mSimulation;
    float4 mDebugPreviewColor;
    float4 mFft;// Reciprocal cascade lengths XYZ, active cascade count W.
    float4 mGeometryLod;// Local camera XZ and focus radii XZ.
    float4x4 mWorldToLocal;
    float4 mBounds;    // Local width/depth, maximum world depth, animation time.
    float4 mScattering;// Inverse metres, HG anisotropy.
    float4 mCoast;     // Foam depth, amount, wave speed, projected-grid row count.
    float4 mCaustics;  // Strength, cycles per metre, depth range, reserved.
    Pointer mTerrainGrids;
    uint2 mTerrainReserved;
    Pointer mCoastField;
    Pointer mCoastHistory;
    float4 mCoastPatch;   // Local origin XZ, local cell size XZ (one world metre).
    float4 mCoastPrevious;// Previous origin XZ, simulation delta, reset flag.
    float4 mCoastSettings;// Foam lifetime in seconds, full wave depth in metres.
    uint4 mCoastRange;    // First sample, side length.
    uint4 mAirResources;  // Aerial radiance, transmittance, sampler, reserved.
    float2 mScreenSpace;  // Trace distance/thickness in metres.
    uint2 mRefractionTextures; // Clipped background color/depth SRVs, or invalid.
    Pointer mInteractors;
    uint2 mInteractorRange;
    float4 mDynamics;// Ripple speed, damping, foam diffusivity and orbital transport.
    uint4 mArtTextures;// Foam mask, normal map, repeat sampler, reserved.
    float4 mArtSettings;// Foam tiling/contrast, normal tiling/strength.
    float4 mArtScroll;// Scroll metres/sec XY, mask strength, reserved.
    Pointer mPatches;
    uint2 mPatchRange;// First quadtree patch, patch count.
    Pointer mWakeField;   // Wake height per coast cell ( WaterWake_Comp ).
    Pointer mWakeSources; // WaterWakeSource records.
    uint2 mWakeRange;     // First wake source, source count.
    Pointer mDisplacementField;// The FFT's displacement and gradients, for whoever has only the surface.
    Pointer mGradientField;
    Pointer mWaveField;
    uint2 mDryRange;      // How many dry areas there are; reserved.
    Pointer mDryAreas;    // WaterDryArea records ( WaterDry_Helpers ).
    Pointer mRiver;       // RiverVertex records ( WaterRiver_Helpers ).
    uint2 mRiverReserved;
    uint4 mRiverGrid;     // Rows, columns, the records of the waters it starts and ends in ( or none ).
    float4 mLook;         // Crest light, underwater blend in metres, debug view, wave height in metres.
    float4 mRiverLook;    // Bank and rapids foam, length in metres, reserved.
};

// One object in the water ( WaterInteractorGPU ).
struct WaterInteractor {
    float4 mPositionRadius;
    float4 mVelocityStrength;
    float4 mPreviousFoam;
};

struct WaterWakeSource {
    float4 mPositionAge;// Water-local XZ, age in seconds, source radius in metres.
    float4 mStrength;   // Displaced volume in cubic metres, reserved.
};

struct WaterParameters {
    Pointer mVertices;
    Pointer mIndices;
    Pointer mCamera;
    Pointer mSurfaces;
    Pointer mWaves;
    Pointer mLights;
    uint mSurface;
    uint mLightCount;
    uint mEnvironment;
    uint mIrradiance;
    uint mBrdf;
    uint mSampler;
    float mEnvironmentScale;
    int mToneMap;
    uint mSceneColor;
    uint mSceneDepth;
    uint mScreenSampler;
    Pointer mFftDisplacement;
    Pointer mFftGradients;
    Pointer mShadows;
    uint mShadowCount;
    uint mActor; // the plane's number in an actor mask ( WaterActor_Frag )
};

struct WaterVaryings {
    float4 mPosition : SV_Position;
    float2 mGrid : TEXCOORD0;
    float3 mWorldPosition : TEXCOORD1;
    float2 mRestPosition : TEXCOORD2;
    float mMeshFootprint : TEXCOORD3;
    // Rivers only: velocity XZ, foam and depth, then slope XZ, share of the half width and the
    // distance from the source, then how much it is the water it starts and ends in.
    float4 mFlow : TEXCOORD4;
    float4 mPlace : TEXCOORD5;
    float2 mJoin : TEXCOORD6;
};

static const uint kWaterAdaptiveGeometry = 512u;
static const uint kWaterDistantReflectionFilter = 1024u;
static const uint kWaterQuadtreeGeometry = 2048u;
static const uint kWaterSeaFoam = 4096u;     // Foam from the FFT patches, which lasts.
static const uint kWaterWaveCaustics = 8192u;
static const uint kWaterRiver = 16384u;
static const uint kWaterUnbounded = 64u;     // An infinite ocean: no edges.

// Quadtree water ( CDLOD; Strugar 2009, "Continuous Distance-Dependent Level of Detail for
// Rendering Heightmaps" ): each selected node is one instance of a patch of kWaterPatchQuads^2
// quads. Keep in sync with WaterSimulationModule.cc.
static const uint kWaterPatchQuads = 16;
static const uint2 kWaterQuadCorners[6] = { uint2( 0, 0 ), uint2( 0, 1 ), uint2( 1, 0 ), uint2( 1, 0 ), uint2( 0, 1 ), uint2( 1, 1 ) };

struct WaterPatch {
    float4 mArea; // Local origin XZ, node size, reserved.
    float4 mMorph;// Morph start and end distance in local units, reserved.
};

WaterPatch LoadWaterPatch( WaterSurface surface, uint instance ) {
    return LoadBufferValue<WaterPatch>( surface.mPatches, ( surface.mPatchRange.x + instance ) * sizeof( WaterPatch ) );
}

// Patch grid point -> rest position. Each vertex blends toward the next coarser grid as the
// camera distance d crosses the morph band ( CDLOD section 2.3 ):
//   k = saturate( ( d - start ) / ( end - start ) ),
//   p' = p - frac( g / 2 ) * 2 * cell * k,
// which moves odd grid points onto their even neighbours, so a patch meets its coarser
// neighbour without cracks once k reaches 1 at the range boundary. Points past the plane's
// edge are clamped onto it.
float3 GetWaterPatchRest( WaterSurface surface, WaterPatch patch, float2 grid ) {
    float cell = patch.mArea.z / kWaterPatchQuads;
    float2 rest = patch.mArea.xy + grid * cell;
    float3 camera = float3( surface.mGeometryLod.x, surface.mGeometryLod.w, surface.mGeometryLod.y );
    float distance = length( float3( rest.x - camera.x, camera.y, rest.y - camera.z ) );
    float morph = saturate( ( distance - patch.mMorph.x ) / max( patch.mMorph.y - patch.mMorph.x, 1e-5 ) );

    rest -= frac( grid * .5 ) * 2 * cell * morph;
    rest = clamp( rest, float2( 0 ), surface.mBounds.xy );
    return float3( rest.x, 0, rest.y );
}
static const uint kWaterSimulationFft = 2;// WaterSimulationType::eFastFourierTransform.

// Periodic bilinear lookup in the FFT output. Coordinates use the same rest plane
// in the vertex and pixel shaders, including when the surface moves horizontally.
struct WaterFftSample {
    uint2 mLower;
    uint2 mUpper;
    float2 mBlend;
};

WaterFftSample GetWaterFftSample( float2 rest, float inversePatchLength ) {
    float2 samplePosition = frac( rest * inversePatchLength ) * kWaterFftResolution;
    WaterFftSample sample;
    sample.mLower = uint2( samplePosition ) & kWaterFftMask;
    sample.mUpper = ( sample.mLower + 1 ) & kWaterFftMask;
    sample.mBlend = frac( samplePosition );
    return sample;
}

float4 SampleWaterFft( Pointer field, uint offset, WaterFftSample sample, uint stride ) {
    BufferReference<float4> values = ( BufferReference<float4> )field;
    float4 a = values[offset + WaterFftIndex( sample.mLower ) * stride];
    float4 b = values[offset + WaterFftIndex( uint2( sample.mUpper.x, sample.mLower.y ) ) * stride];
    float4 c = values[offset + WaterFftIndex( uint2( sample.mLower.x, sample.mUpper.y ) ) * stride];
    float4 d = values[offset + WaterFftIndex( sample.mUpper ) * stride];
    return lerp( lerp( a, b, sample.mBlend.x ), lerp( c, d, sample.mBlend.x ), sample.mBlend.y );
}

// Sum of directional waves evaluated at the REST position (GPU Gems 1, chapter 1);
// sampling later waves at an already displaced position would change the model.
// The analytic tangents give a shading normal consistent with the displaced mesh.
// Local XZ is the water plane; speed is in world units per second before entity scale.
void EvaluateWater( float3 rest, WaterSurface surface, Pointer waveAddress,
    out float3 position, out float3 tangentX, out float3 tangentZ ) {
    position = rest;
    tangentX = float3( 1, 0, 0 );
    tangentZ = float3( 0, 0, 1 );
    BufferReference<WaterWave> waves = ( BufferReference<WaterWave> )waveAddress;
    for ( uint i = 0; i < surface.mSimulation.y; ++i ) {
        WaterWave wave = waves[surface.mSimulation.x + i];
        float2 direction = wave.mDirectionAmplitudeFrequency.xy;
        float amplitude = wave.mDirectionAmplitudeFrequency.z;
        float frequency = wave.mDirectionAmplitudeFrequency.w;// 2*pi / wavelength
        float phase = frequency * dot( direction, rest.xz ) + wave.mPhaseHorizontal.x;
        float sine;
        float cosine;
        sincos( phase, sine, cosine );
        position.y += amplitude * sine;
        float slope = amplitude * frequency * cosine;
        tangentX.y += direction.x * slope;
        tangentZ.y += direction.y * slope;

        if ( surface.mSimulation.z == 1 ) {// Gerstner: horizontal crest compression
            float horizontal = wave.mPhaseHorizontal.y;
            position.xz += horizontal * direction * cosine;
            float compression = horizontal * frequency * sine;
            tangentX.xz -= compression * direction.x * direction;
            tangentZ.xz -= compression * direction.y * direction;
        }
    }
}

// Query the generated terrain rather than a visible screen-depth pixel. Sampling
// the same triangles keeps shorelines stable across camera moves and sculpting.
float WaterBedDepth( WaterSurface surface, float2 rest ) {
    float3 water = mul( surface.mWorld, float4( rest.x, 0, rest.y, 1 ) ).xyz;
    float3 up = normalize( mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) ) );
    float result = surface.mBounds.z;
    uint count = GetTerrainGridCount( surface.mTerrainGrids );
    for ( uint i = 0; i < count; ++i ) {
        TerrainGrid terrain = LoadTerrainGrid( surface.mTerrainGrids, i );

        // Heightfields are sampled vertically: translation, yaw and scale work;
        // tilted heightfields need a separate general ray/triangle query.
        float3 terrainUp = normalize( mul( ( float3x3 )terrain.mWorld, float3( 0, 1, 0 ) ) );
        if ( dot( terrainUp, up ) < .999 ) {
            continue;
        }

        float3 local = mul( terrain.mWorldToLocal, float4( water, 1 ) ).xyz;
        float2 position = ( local.xz - terrain.mOrigin ) / terrain.mSpacing;

        if ( any( position < 0 ) || any( position > float2( GetTerrainLastPoint( terrain ) ) ) || IsTerrainHole( terrain, int2( position ) ) ) {
            continue;
        }

        float3 tangent;
        float3 bitangent;
        float3 point = SampleTerrainTriangle( terrain, position, tangent, bitangent ).xyz;

        result = min( result, dot( water - mul( terrain.mWorld, float4( point, 1 ) ).xyz, up ) );
    }

    return result;
}

float WaterWaveWeight( WaterSurface surface, float2 rest ) {
    return smoothstep( 0.0, max( surface.mCoastSettings.y, .1 ), WaterBedDepth( surface, rest ) );
}

// Map the water-local position into the precomputed coast field. Stored depth/shore controls
// are reused for wave attenuation and foam.
float4 WaterCoastLookup( Pointer field, WaterSurface surface, float2 rest, float2 origin ) {
    float2 grid = ( rest - origin ) / surface.mCoastPatch.zw - .5;
    uint side = surface.mCoastRange.y;
    uint2 a = uint2( clamp( floor( grid ), 0.0, float( side - 1 ) ) );
    uint2 b = min( a + 1, side - 1 );
    float2 f = frac( grid );
    BufferReference<float4> values = ( BufferReference<float4> )field;
    uint offset = surface.mCoastRange.x;
    return lerp( lerp( values[offset + a.y * side + a.x], values[offset + a.y * side + b.x], f.x ), lerp( values[offset + b.y * side + a.x], values[offset + b.y * side + b.x], f.x ), f.y );
}

float WaterInteractionHeight( WaterSurface surface, float2 rest ) {
    float2 grid = ( rest - surface.mCoastPatch.xy ) / surface.mCoastPatch.zw;
    float edge = min( min( grid.x, grid.y ), min( surface.mCoastRange.y - grid.x, surface.mCoastRange.y - grid.y ) );
    if ( surface.mDynamics.x == 0 || surface.mCoastField == 0 || edge <= 1 ) {
        return 0;
    }
    float height = WaterCoastLookup( surface.mCoastField, surface, rest, surface.mCoastPatch.xy ).z;
    // Kelvin wakes ride on the same cells; a plane without sources this frame has none.
    if ( surface.mWakeRange.y > 0 && surface.mWakeField != 0 ) {
        height += WaterCoastLookup( surface.mWakeField, surface, rest, surface.mCoastPatch.xy ).x;
    }
    return height * smoothstep( 1, 16, edge ) / max( length( mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) ) ), .0001 );
}

float WaterPersistentFoam( WaterSurface surface, float2 rest, float fallback ) {
    float2 grid = ( rest - surface.mCoastPatch.xy ) / surface.mCoastPatch.zw;
    float edge = min( min( grid.x, grid.y ), min( surface.mCoastRange.y - grid.x, surface.mCoastRange.y - grid.y ) );

    if ( edge <= 1 || surface.mCoastField == 0 ) {
        return fallback;
    }

    float foam = WaterCoastLookup( surface.mCoastField, surface, rest, surface.mCoastPatch.xy ).y;
    return lerp( fallback, foam, smoothstep( 1, 16, edge ) );
}

// Projected-grid ocean: the camera ray through a screen-grid vertex is intersected
// with the water plane (origin p0, normal n):
//   t = ( ( p0 - o ) . n ) / ( d . n )
// The ray direction is built from view-space points to avoid kilometre-scale
// cancellation. The grid follows the view while wave/rest coordinates stay anchored
// in world space; hits beyond the far plane and rays near the horizon are clamped
// back onto the plane to keep the mesh finite.
// Ref: Wicked Engine oceanSurfaceVS.hlsl / oceanSurfaceHF.hlsli
float3 WaterProjectedOceanRest( WaterSurface surface, CameraInfo camera, float2 uv ) {
    float2 ndc = ( uv * 2 - 1 ) * 1.15;
    ndc.y = -ndc.y;

    float4 a = mul( camera.mInverseProjection, float4( ndc, .25, 1 ) );
    float4 b = mul( camera.mInverseProjection, float4( ndc, .75, 1 ) );

    float3 pa = a.xyz / a.w;
    float3 pb = b.xyz / b.w;

    bool firstNear = dot( pa, pa ) < dot( pb, pb );

    float3 nearPoint = firstNear ? pa : pb;
    float3 farPoint = firstNear ? pb : pa;

    bool ortho = camera.mProjection[3][3] != 0;
    float3 viewDirection = normalize( ortho ? farPoint - nearPoint : farPoint );
    float3x3 rotation = transpose( ( float3x3 )camera.mViewMatrix );
    float3 direction = normalize( mul( rotation, viewDirection ) );
    float3 origin = camera.mViewPosition.xyz;

    if ( ortho ) {
        origin += mul( rotation, nearPoint - viewDirection * dot( nearPoint, viewDirection ) );
    }

    float3 up = normalize( mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) ) );
    float3 planeOrigin = mul( surface.mWorld, float4( 0, 0, 0, 1 ) ).xyz;
    float denominator = dot( direction, up );
    float height = dot( planeOrigin - origin, up );
    float maximum = camera.mPlanes.y * .98;
    float distance = abs( denominator ) > 1e-7 ? height / denominator : -1;
    float3 world;

    if ( distance > 0 ) {
        world = origin + direction * min( distance, maximum / max( -viewDirection.z, .1 ) );
        // Clamping a distant ray must still leave the vertex on the water plane.
        world += up * dot( planeOrigin - world, up );
    }
    else {
        float3 horizontal = direction - up * denominator;
        horizontal *= rsqrt( max( dot( horizontal, horizontal ), 1e-10 ) );
        world = origin + up * height + horizontal * maximum;
    }

    return mul( surface.mWorldToLocal, float4( world, 1 ) ).xyz;
}

// Match the normal pyramid's phase convention: base samples sit on integer
// lattice points, and each box reduction moves their centres by half a cell.
float3 GetWaterFftDisplacementLevel( Pointer field, uint sampleOffset, float2 uv, uint level ) {
    uint resolution = kWaterFftResolution >> level;
    uint mask = resolution - 1;
    float shift = .5 * ( 1 - float( resolution ) / kWaterFftResolution );

    float2 position = frac( uv ) * resolution - shift;
    uint2 lower = uint2( int2( floor( position ) ) ) & mask;
    uint2 upper = ( lower + 1 ) & mask;
    float2 blend = frac( position );

    uint offset = GetWaterFftDisplacementPatchOffset( sampleOffset ) + GetWaterFftGradientMipOffset( level );
    BufferReference<float4> values = ( BufferReference<float4> )field;

    float3 a = values[offset + lower.y * resolution + lower.x].xyz;
    float3 b = values[offset + lower.y * resolution + upper.x].xyz;
    float3 c = values[offset + upper.y * resolution + lower.x].xyz;
    float3 d = values[offset + upper.y * resolution + upper.x].xyz;

    return lerp( lerp( a, b, blend.x ), lerp( c, d, blend.x ), blend.y );
}

float3 GetWaterFftDisplacement( WaterSurface surface, Pointer field, float2 rest, float footprint ) {
    float3 displacement = 0;
    for ( uint cascade = 0; cascade < uint( surface.mFft.w ); ++cascade ) {
        float inverseLength = surface.mFft[cascade];

        // Geometry resolves the mean height over its cell, shading resolves the
        // smaller pixel footprint, and the remaining slope variance enters GGX.
        // This adapts the hierarchy in Bruneton et al., not their exact BRDF.
        // https://doi.org/10.1111/j.1467-8659.2009.01618.x
        float lod = clamp( log2( max( footprint * inverseLength * kWaterFftResolution, 1.0 ) ), 0.0, float( kWaterFftGradientMipCount - 1 ) );
        uint low = uint( floor( lod ) );
        uint high = min( low + 1, kWaterFftGradientMipCount - 1 );
        uint offset = surface.mSimulation.w + cascade * kWaterFftSampleCount;

        float3 value = GetWaterFftDisplacementLevel( field, offset, rest * inverseLength, low );
        if ( high != low ) {
            value = lerp( value, GetWaterFftDisplacementLevel( field, offset, rest * inverseLength, high ), frac( lod ) );
        }

        displacement += value;
    }
    return displacement;
}

// How far below the moving surface a place is, in metres; negative above it. The rest position whose
// displaced point lies over the place is found by fixed-point steps, as the CPU does ( SampleWaterSurface ).
float GetWaterDepthBelowWaves( WaterSurface surface, float3 position ) {
    static const uint kSteps = 3;
    float3 local = mul( surface.mWorldToLocal, float4( position, 1 ) ).xyz;
    float2 rest = local.xz;
    float3 displacement = 0;

    if ( ( surface.mGeometry.w & kWaterRiver ) == 0 ) {
        for ( uint step = 0; step < kSteps; ++step ) {
            if ( surface.mSimulation.z == kWaterSimulationFft ) {
                displacement = GetWaterFftDisplacement( surface, surface.mDisplacementField, rest, 0 );
            }
            else {
                float3 displaced;
                float3 tangentX;
                float3 tangentZ;
                EvaluateWater( float3( rest.x, 0, rest.y ), surface, surface.mWaveField, displaced, tangentX, tangentZ );
                displacement = displaced - float3( rest.x, 0, rest.y );
            }

            displacement *= WaterWaveWeight( surface, rest );
            rest = local.xz - displacement.xz;
        }

        displacement.y += WaterInteractionHeight( surface, rest );
    }

    return ( displacement.y - local.y ) * length( mul( ( float3x3 )surface.mWorld, float3( 0, 1, 0 ) ) );
}

float2 GetWaterAsinh( float2 value ) {
    float2 magnitude = abs( value );
    return sign( value ) * log( magnitude + sqrt( magnitude * magnitude + 1 ) );
}

float3 GetWaterGridRest( WaterSurface surface, CameraInfo camera, float2 uv ) {
    if ( ( surface.mGeometry.w & 64u ) != 0 ) {
        return WaterProjectedOceanRest( surface, camera, uv );
    }

    float2 rest = uv * surface.mBounds.xy;
    if ( ( surface.mGeometry.w & kWaterAdaptiveGeometry ) != 0 ) {
        float2 centre = clamp( surface.mGeometryLod.xy, float2( 0 ), surface.mBounds.xy );
        float2 radius = surface.mGeometryLod.zw;
        float2 low = GetWaterAsinh( -centre / radius );
        float2 high = GetWaterAsinh( ( surface.mBounds.xy - centre ) / radius );
        float2 exponent = lerp( low, high, uv );

        rest = centre + radius * .5 * ( exp( exponent ) - exp( -exponent ) );

        // Keep authored boundaries exact despite cancellation at the endpoints.
        rest = select( uv <= 0, float2( 0 ), select( uv >= 1, surface.mBounds.xy, rest ) );
    }

    return float3( rest.x, 0, rest.y );
}
