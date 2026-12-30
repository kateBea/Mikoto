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

// Shared ray-scene layouts, hit payloads and indexed-geometry loads. CPU uploads and ray stages
// must preserve these field offsets and index conventions.

#pragma once

#include "base/MaterialGraph_Helpers.slang"
#include "base/PathTracing_Constants.slang"
#include "base/TextureTransform_Helpers.slang"
#include "base/BufferReference.slang"
#include "base/PushConstants.slang"
#include "openpbr/OpenPbr_Tables.slang"

// The device builds bottom levels from clusters ( VirtualRayGeometry ), so hits may lie in one.
#if defined( MKT_CLUSTER_RAYS )
#include "base/Geometry_Helpers.slang"
#include "base/VirtualGeometry.slang"
#endif

// CPU layout: RayTracingModule::FrameConstants. Shapes live in two buffer pairs: the
// ray-traced shapes packed on the CPU (mAttributes, mIndices) and the raster arena
// (mArenaAttributes, mArenaIndices). Shapes deformed on the GPU take their positions and
// normals from mDeformed instead. Closest hit reads the exact positions each BLAS was
// built from, so the intersection is reconstructed bit for bit.
struct FrameParameters {
    float4x4 mInverseViewProjection;
    float4 mCamera;
    float4x4 mShutterInverseViewProjection;// the camera where the shutter opens ( motion blur )
    float4 mShutter;// xyz its position; w nonzero: camera samples spread over the shutter ( PathTracing_Camera )
    uint4 mFrame;// frame number, samples per frame, scattering depth, path mode
    uint64_t mScene;// what rays meet ( OpenRayScene )
    uint mOutput;
    uint mPadding;
    uint4 mOptions;// Indirect history samples, shadow SPP (zero disables), hybrid flags, sample/depth cap.
    uint64_t mAttributes;
    uint64_t mIndices;
    uint64_t mData;
    uint64_t mViewEffects;
    uint mHistory;
    uint mAuxiliary;
    uint mMaterialSampler;
    uint mAtmosphereSampler;
    uint mAtmosphereTextures[3];
    uint mLightTree;// byte offset of the LightTreeHeader in mData; zero without bounded lights
    uint64_t mArenaAttributes;
    uint mOcclusionOutput;
    uint mOcclusionHistory;
    uint4 mOcclusion;// Enabled, samples, accumulated samples, cosine sampling.
    float mOcclusionMaxDistance;
    OpenPbrTableBindings mOpenPbrTables;// OpenPBR's precomputed tables ( OpenPbrTablesModule )
    uint64_t mVolumes;
    uint64_t mDenoiser;// what the denoisers' frame needs ( PathTracing_DenoiserOutput ), or zero
    uint64_t mArenaIndices;
    uint64_t mDeformed;// RayTracingDeform_Comp output: float4 positions, normals, previous positions
    uint64_t mTerrainSurfaces;// TerrainSurfaceData records ( RaySurfaceTerrain ), or zero
    uint64_t mEnvironmentDistribution;// the sky's importance table ( pbrt/InfiniteLights.slang ), or zero
    uint64_t mRgbToSpectrumTable;// the RGB-to-spectrum table ( pbrt/Spectrum.slang ), or zero
    uint mSpectral;// nonzero: path tracing carries sampled wavelengths instead of RGB
    float mUnlitLight;// the light of an unlit surface's white ( GetUnlitLight )
    uint64_t mDecals;// the view's DecalFrame ( base/Decal_Helpers ), or zero
    uint2 mDispatchSize;// the traced image, in pixels: the compute dispatch rounds up to whole groups
    uint4 mAovImages;// reference AOVs ( RenderPathAovs ): albedo + depth, normal + coverage, specular albedo; w nonzero when written
    float4 mSampling;// x firefly cap ( shader units ) or zero, y auto cap ratio or zero, z adaptive threshold or zero, w regularization roughness or zero
    uint4 mSamplingImages;// x the per-pixel statistics adaptive sampling keeps ( RGBA32F ), or zero; y samples taken that no longer count
    float4 mShadowCatcher;// x nonzero: an infinite shadow-catcher ground plane at height y ( PathTracing_ShadowCatcher )
    uint64_t mClouds;// the clouds' CloudsFrameData, traced as a medium ( PathTracing_Clouds ), or zero
    uint64_t mWaterSurfaces;// WaterSurface records ( RaySurfaceWater ), or zero
    uint64_t mRestir;// the ReSTIR frame ( Restir_Surface ), or zero when the real-time mode does not resample
    uint64_t mRadianceCache;// the radiance cache's frame ( RadianceCache ), or zero when the real-time mode has none
    uint64_t mPathGuiding;// path guiding's frame ( PathGuiding ), or zero when reference paths are not guided
    uint2 mUpscaleGuides;// hybrid lighting at half resolution: the images the upscale reads ( PathTracing_Hybrid )
    uint mRasterDistances;// hybrid lighting: how far away raster drew each pixel's mesh ( SurfaceGuides )
    uint mIndirectScale;// hybrid lighting: pixels per pixel of indirect light and axis
    uint64_t mTextureRequests;// how large hits want each material's textures ( TextureRequest_Helpers )
    uint64_t mAmbientLight;// the light around the camera ( AmbientLightFrame ), or zero
    uint64_t mProbeBake;// the probes to bake ( ProbeBakeFrame ), or zero
    uint64_t mWeather;// rain, wet ground and snow ( WeatherFrame ), or zero
    uint64_t mGeometry;// the view's GeometrySceneRecord, for hits on clusters, or zero
    float4 mClusterDetail;// what clusters may be off by: x times the distance from the camera, plus y
    uint64_t mSunShadow;// SunShadowRayFrame, or zero
    uint64_t mEndPadding;
};

struct PushParameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT_BUFFER( PushParameters, Push );
// The frame record. Each use reads just the field it names, straight from the buffer, so there
// is nothing to load first and every stage ( ray generation, closest hit, miss ) can use it.
#if defined( MKT_SUPPORT_D3D12 )
#define Parameters LoadBufferValue<FrameParameters>( Push.mFrame, 0 )
#else
#define Parameters ( ( ( FrameParameters * )Push.mFrame )[0] )
#endif

// The pixel a path belongs to and the traced image's size. Ray generation reads its launch; the
// compute variant ( MKT_PATH_COMPUTE, inline ray queries ) sets the pixel from its thread before
// tracing, and reads the size from the frame record, as its groups may run past the image.
#if defined( MKT_PATH_COMPUTE )
static uint2 gPathPixel = uint2( 0 );

uint2 GetPathPixel() {
    return gPathPixel;
}

uint2 GetPathDimensions() {
    return Parameters.mDispatchSize;
}
#else
uint2 GetPathPixel() {
    return DispatchRaysIndex().xy;
}

uint2 GetPathDimensions() {
    return DispatchRaysDimensions().xy;
}
#endif

// Note on shader size: Slang's direct SPIR-V output inlines every call, and so does the driver
// for whatever is left out of line, so a routine costs one copy per call site. The driver's
// compile time grows faster than the instruction count, and past a limit it refuses the pipeline
// ( NVIDIA: VK_ERROR_INITIALIZATION_FAILED ). [noinline] does not help: the driver inlines the
// call anyway, without the per-site trimming Slang would have done, so the shader ends up bigger.
// What keeps the ray generation shader small is calling its heavy routines ( EvaluateSurface,
// IntersectSurface, EvaluateBSDF, SampleBSDF, ShadowTransmittance ) from as few places as
// possible: one scattering site in the path loop ( PathTracing_Integrator.slang ) and one
// connection for every light kind ( ConnectLightSample, pbrt/Lights.slang ).

// The payload names the hit and nothing more, as vk_gltf_renderer's: ray generation rebuilds the
// position, its error bound and the geometric normal from these while it evaluates the surface
// ( EvaluateSurface ), so closest hit loads no vertices and the trace call keeps fewer live values.
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/main/shaders/raytracer_interface.h.slang
[raypayload] struct Hit {
    float mDistance : read( caller ) : write( caller, closesthit, miss );
    uint mTriangle : read( caller ) : write( caller, closesthit );// global triangle id: the instance's first triangle + PrimitiveIndex()
    uint mInstance : read( caller ) : write( caller, closesthit );// TLAS instance index
    float2 mBarycentrics : read( caller ) : write( caller, closesthit );
};

// These records mirror RayTracingModule's packed scene upload.
struct SceneRecord {
    uint mMaterialCount;
    uint mLightCount;
    uint mEmitterCount;
    uint mLightOffset;
    uint mEmitterOffset;
    int mEnvironment;
    uint mFaceOffset;
    uint mHasFaces;
    uint mInstanceOffset;
    uint mInstanceCount;
    uint mDirectionalLightCount;// lights are packed directional first
    uint mPadding;
};

// One TLAS instance (RayTracingModule's WorldRayTracingData::Instance). Shapes are
// stored once in object space; this record places one copy of a shape:
//
//   world position = ObjectToWorld * p,   world normal = normalize( n * WorldToObject )
//
// A hit's global triangle id t ( the record's mTriangleOffset plus PrimitiveIndex; the TLAS
// InstanceID has only 24 bits, too few for large scenes ) reads its
// shape-local indices at mFirstIndex + 3 ( t - mTriangleOffset ). The shape's streams
// sit at the given byte offsets (float3 position and normal, float4 colour, float2 UVs
// per vertex) in the arena or in the packed shape buffers.
struct InstanceRecord {
    float4 mObjectToWorld[3];
    float4 mWorldToObject[3];
    uint mMaterial;
    uint mTriangleOffset;
    uint mFirstIndex;
    uint mFlags;
    uint mPositionOffset;
    uint mNormalOffset;
    uint mColorOffset;
    uint mUv0Offset;
    uint mUv1Offset;
    uint mHistoryVertex;// First previous-position slot: packed history, or the deformed buffer ( float4 index ).
    uint mSurface;      // Surface instances: kind << RaySurfaceKindShift | record in the kind's buffer. Drawn faces: raster's instance + 1.
    uint mDecalLayers;  // the decal layers the instance receives ( base/Decal_Helpers )
};

// InstanceRecord::mSurface; mirrors RaySurfaceKind and kRaySurfaceKindShift.
static const uint RaySurfaceKindShift = 24;
static const uint RaySurfaceRecordMask = ( 1u << RaySurfaceKindShift ) - 1u;
static const uint RaySurfaceTerrain = 0;
static const uint RaySurfaceWater = 1;
static const uint RaySurfaceHair = 3;

// InstanceRecord::mFlags; mirrors kRayInstanceArenaBit, kRayInstanceDeformedBit and
// kRayInstanceSurfaceBit. A deformed instance takes its positions and normals ( byte offsets
// into mDeformed, float4 each ) from the deformed buffer; an arena one reads its other streams
// from the arena. A surface ( terrain ) is deformed without the arena: indices and UVs are
// packed, and its colours come from the deformed buffer too.
static const uint InstanceArenaBit = 1u << 0;
static const uint InstanceDeformedBit = 1u << 1;
static const uint InstanceSurfaceBit = 1u << 2;
// Made of clusters: mFirstIndex is the virtual mesh, and a hit's triangle the identity that raster gives a cluster's
// triangle ( PackVirtualTriangle ), which has its highest bit set and so never meets another instance's.
static const uint InstanceClusterBit = 1u << 3;
// Hair as tubes: a triangle is a tube from its first vertex to the second, and a position's w the radius.
static const uint InstanceTubeBit = 1u << 4;

// Object-space shading vertex gathered from a shape's streams.
struct VertexRecord {
    float4 mPosition;
    float4 mNormal;
    float4 mUV;
    float4 mColor;
};

#include "base/ColorGradient_Helpers.slang"
#include "base/MaterialParameters.slang"

struct LightRecord {
    // Spot.xy: spot cone cosines; Spot.z: emitting sphere radius or solar half-angle (radians).
    float4 mPositionType;
    float4 mDirectionRadius;
    float4 mColorIntensity;// Color, and intensity in shader units as LightInfo.mIntensity ( LightUnits.hh ).
    float4 mSpot;
    float4 mProfileNadir;  // an IES profile's photometric axis ( xyz ), for point and spot lights
    float4 mProfileTangent;// its zero horizontal angle ( xyz ); w the profile's byte offset in the scene data ( bits ), zero without
};

// Emissive triangle, sorted by global triangle id. mArea is in world space; mBitTrail is its
// path through the light tree ( pbrt/LightSampler.slang ).
struct EmitterRecord {
    uint mTriangle;
    float mArea;
    uint mInstance;
    uint mBitTrail;
    uint4 mPadding;
};

SceneRecord GetSceneData() {
    return LoadBufferValue<SceneRecord>( Parameters.mData, 0 );
}

InstanceRecord LoadInstanceRecord( uint instance ) {
    uint offset = GetSceneData().mInstanceOffset;
    return LoadBufferValue<InstanceRecord>( Parameters.mData, offset + instance * sizeof( InstanceRecord ) );
}

float3x4 GetObjectToWorld( InstanceRecord instance ) {
    return float3x4( instance.mObjectToWorld[0], instance.mObjectToWorld[1], instance.mObjectToWorld[2] );
}

float3x4 GetWorldToObject( InstanceRecord instance ) {
    return float3x4( instance.mWorldToObject[0], instance.mWorldToObject[1], instance.mWorldToObject[2] );
}

bool IsArenaInstance( InstanceRecord instance ) {
    return ( instance.mFlags & InstanceArenaBit ) != 0;
}

bool IsDeformedInstance( InstanceRecord instance ) {
    return ( instance.mFlags & InstanceDeformedBit ) != 0;
}

bool IsSurfaceInstance( InstanceRecord instance ) {
    return ( instance.mFlags & InstanceSurfaceBit ) != 0;
}

bool IsTubeInstance( InstanceRecord instance ) {
#if defined( MKT_SUPPORT_VULKAN )
    return ( instance.mFlags & InstanceTubeBit ) != 0;
#else
    return false;
#endif
}

bool IsClusterInstance( InstanceRecord instance ) {
#if defined( MKT_CLUSTER_RAYS )
    return ( instance.mFlags & InstanceClusterBit ) != 0;
#else
    return false;
#endif
}

/** Names the triangle a ray met by its place in the bottom level and, for those made of clusters, the cluster's ID. */
uint GetHitTriangle( InstanceRecord instance, uint primitive, int cluster ) {
    return ( IsClusterInstance( instance ) ? uint( cluster ) : instance.mTriangleOffset ) + primitive;
}

uint GetSurfaceKind( InstanceRecord instance ) {
    return instance.mSurface >> RaySurfaceKindShift;
}

uint GetSurfaceRecord( InstanceRecord instance ) {
    return instance.mSurface & RaySurfaceRecordMask;
}

// A surface keeps a per-vertex scalar in its positions' w: the normalised height for terrain.
float LoadSurfaceScalar( InstanceRecord instance, uint vertex ) {
    return LoadBufferValue<float4>( Parameters.mDeformed + instance.mPositionOffset, vertex * sizeof( float4 ) ).w;
}

uint64_t GetInstanceAttributes( InstanceRecord instance ) {
    return IsArenaInstance( instance ) ? Parameters.mArenaAttributes : Parameters.mAttributes;
}

#if defined( MKT_CLUSTER_RAYS )
// The cluster of a triangle's or a vertex's identity.
VirtualClusterView LoadRayCluster( InstanceRecord instance, uint identity ) {
    GeometrySceneRecord scene = LoadGeometryScene( Parameters.mGeometry );
    VirtualClusterView view;
    view.mMesh = LoadVirtualMesh( scene, instance.mFirstIndex );
    view.mPage = 0;
    view.mCluster = ( VirtualCluster )0;

    // Rays meet the ordinary version of meshes with parts ( VirtualRayGeometry ).
    view.mPartIndex = kVirtualNoIndex;
    view.mPart = LoadVirtualPart( scene, view.mMesh, kVirtualNoIndex );

    // What was hit a frame ago ( ReSTIR ) may have left memory since.
    VirtualGroup group = LoadVirtualGroup( scene, view.mMesh, GetVirtualTriangleGroup( identity ) );
    if ( group.mPage != kVirtualNoIndex ) {
        view.mPage = GetVirtualPage( scene, group );
        view.mCluster = LoadVirtualCluster( view.mPage, GetVirtualTriangleCluster( identity ) );
    }

    return view;
}

static const uint kClusterElementMask = kVirtualMaxTriangles - 1;

// A cluster's vertices are named like its triangles: by the cluster's identity plus their place in it.
uint3 LoadClusterTriangle( InstanceRecord instance, uint triangle ) {
    VirtualClusterView view = LoadRayCluster( instance, triangle );
    uint3 corners = view.mPage != 0 ? LoadVirtualTriangle( view, triangle & kClusterElementMask ) : uint3( 0, 1, 2 );
    return ( triangle & ~kClusterElementMask ) + corners;
}

float3 LoadClusterPosition( VirtualClusterView view, uint vertex ) {
    vertex &= kClusterElementMask;
    return view.mPage != 0 ? LoadVirtualPosition( view, vertex ) : view.mMesh.mGridOrigin + view.mMesh.mGridStep * float3( vertex & 1u, vertex >> 1, 0.0 );
}

VertexRecord LoadClusterVertex( InstanceRecord instance, uint vertex ) {
    VirtualClusterView view = LoadRayCluster( instance, vertex );
    VertexRecord record;
    record.mPosition = float4( LoadClusterPosition( view, vertex ), 0.0 );
    record.mNormal = float4( 0.0, 0.0, 1.0, 0.0 );
    record.mColor = float4( 1.0 );
    record.mUV = float4( 0.0 );

    if ( view.mPage != 0 ) {
        VirtualAttributes attributes = LoadVirtualAttributes( view, vertex & kClusterElementMask );
        record.mNormal = float4( attributes.mNormal, 0.0 );
        record.mColor = attributes.mColor;
        record.mUV = float4( attributes.mUv0, attributes.mUv1 );
    }

    return record;
}
#endif

// Shape-local vertex indices of a global triangle id.
uint3 LoadInstanceTriangle( InstanceRecord instance, uint triangle ) {
#if defined( MKT_CLUSTER_RAYS )
    if ( IsClusterInstance( instance ) ) {
        return LoadClusterTriangle( instance, triangle );
    }
#endif

    uint64_t indices = IsArenaInstance( instance ) ? Parameters.mArenaIndices : Parameters.mIndices;
    uint first = instance.mFirstIndex + 3 * ( triangle - instance.mTriangleOffset );

    return LoadBufferValue<uint3>( indices, first * sizeof( uint ) );
}

// Object-space position, exactly as the BLAS was built from it.
float3 LoadInstancePosition( InstanceRecord instance, uint vertex ) {
#if defined( MKT_CLUSTER_RAYS )
    if ( IsClusterInstance( instance ) ) {
        return LoadClusterPosition( LoadRayCluster( instance, vertex ), vertex );
    }
#endif

    if ( IsDeformedInstance( instance ) ) {
        return LoadBufferValue<float4>( Parameters.mDeformed + instance.mPositionOffset, vertex * sizeof( float4 ) ).xyz;
    }

    return LoadBufferFloat3( GetInstanceAttributes( instance ) + instance.mPositionOffset, vertex * sizeof( float3 ) );
}

// A surface's position. Hair keeps its radius in w.
float4 LoadSurfacePoint( InstanceRecord instance, uint vertex ) {
    return LoadBufferValue<float4>( Parameters.mDeformed + instance.mPositionOffset, vertex * sizeof( float4 ) );
}

// What a hit gives its triangle's vertices. A tube's coordinates are its own ( GetTubeCoordinates ).
float3 GetHitWeights( InstanceRecord instance, float2 barycentrics ) {
    return IsTubeInstance( instance ) ? float3( 1.0 - barycentrics.x, barycentrics.x, 0.0 ) : float3( 1.0 - barycentrics.x - barycentrics.y, barycentrics );
}

// Where a ray met a tube with ends A and B: how far along its middle, and how far beside it, 0 to 1 across
// the width. T is the tube's direction and y the one across that hair's frame has ( ToHairLocal ):
//
//   u = saturate( ( P - A ) . ( B - A ) / |B - A|^2 ),   y = normalize( T x d ),   h = ( O - A ) . y / r
//
// The ray's origin O does for h, since y is at a right angle to the ray.
float2 GetTubeCoordinates( InstanceRecord instance, uint triangle, float3 origin, float3 direction, float distance ) {
    uint first = LoadInstanceTriangle( instance, triangle ).x;
    float3x4 objectToWorld = GetObjectToWorld( instance );
    float4 start = LoadSurfacePoint( instance, first );
    float4 end = LoadSurfacePoint( instance, first + 1 );
    float3 from = mul( objectToWorld, float4( start.xyz, 1.0 ) );
    float3 axis = mul( objectToWorld, float4( end.xyz, 1.0 ) ) - from;

    const float kShortest = 1e-20;
    float along = saturate( dot( origin + direction * distance - from, axis ) / max( dot( axis, axis ), kShortest ) );
    float3 across = cross( axis, direction );
    float size = sqrt( dot( across, across ) );
    float radius = lerp( start.w, end.w, along );
    float beside = size > 0.0 && radius > 0.0 ? clamp( dot( origin - from, across ) / ( size * radius ), -1.0, 1.0 ) : 0.0;
    return float2( along, 0.5 * beside + 0.5 );
}

float3 LoadInstanceNormal( InstanceRecord instance, uint vertex ) {
    if ( IsDeformedInstance( instance ) ) {
        return LoadBufferValue<float4>( Parameters.mDeformed + instance.mNormalOffset, vertex * sizeof( float4 ) ).xyz;
    }

    return LoadBufferFloat3( GetInstanceAttributes( instance ) + instance.mNormalOffset, vertex * sizeof( float3 ) );
}

VertexRecord LoadInstanceVertex( InstanceRecord instance, uint vertex ) {
#if defined( MKT_CLUSTER_RAYS )
    if ( IsClusterInstance( instance ) ) {
        return LoadClusterVertex( instance, vertex );
    }
#endif

    uint64_t attributes = GetInstanceAttributes( instance );

    VertexRecord record;
    record.mPosition = IsSurfaceInstance( instance ) ? LoadSurfacePoint( instance, vertex ) : float4( LoadInstancePosition( instance, vertex ), 0.0 );
    record.mNormal = float4( LoadInstanceNormal( instance, vertex ), 0.0 );
    record.mColor = IsSurfaceInstance( instance ) ?
        LoadBufferValue<float4>( Parameters.mDeformed + instance.mColorOffset, vertex * sizeof( float4 ) ) :
        LoadBufferValue<float4>( attributes + instance.mColorOffset, vertex * sizeof( float4 ) );
    record.mUV = float4( LoadBufferValue<float2>( attributes + instance.mUv0Offset, vertex * sizeof( float2 ) ),
        LoadBufferValue<float2>( attributes + instance.mUv1Offset, vertex * sizeof( float2 ) ) );

    return record;
}

// PBRT's error-bounded spawn points adapted to hardware traversal using NVIDIA's
// reconstruction and transform bounds. With object-space vertices a, b, c and
// barycentrics (u, v):
//
//   p_object = a + u (b - a) + v (c - a)
//   p_world  = M p_object, translation added last so its rounding stays out of the sums
//   n_world  = normalize( cross( b - a, c - a ) * M^-1 )
//
// The inverse transpose keeps the authored outward side outward even when M mirrors,
// so shapes keep their winding and need no per-instance index swap.
//
// The returned error bounds |p_world - exact| per axis. c1 is calibrated for NVIDIA RTX hardware.
// https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
// https://developer.nvidia.com/blog/solving-self-intersection-artifacts-in-directx-raytracing/
void ReconstructHit( float3 a, float3 b, float3 c, float2 barycentrics,
    float3x4 objectToWorld, float3x4 worldToObject,
    out float3 position, out float3 error, out float3 normal ) {
    precise float3 edge1 = b - a;
    precise float3 edge2 = c - a;
    precise float3 objectPosition = a + mad( barycentrics.x, edge1, barycentrics.y * edge2 );

    precise float3 worldPosition;
    for ( uint axis = 0; axis < 3; ++axis ) {
        worldPosition[axis] = objectToWorld[axis][3] +
                              mad( objectToWorld[axis][0], objectPosition.x,
                                  mad( objectToWorld[axis][1], objectPosition.y, objectToWorld[axis][2] * objectPosition.z ) );
    }

    const float c0 = 5.9604644775390625e-8;
    const float c1 = 1.7881397695873602e-7;
    const float c2 = 1.1920931797249068e-7;

    float3 extents = abs( edge1 ) + abs( edge2 ) + abs( abs( edge1 ) - abs( edge2 ) );
    float extent = max( extents.x, max( extents.y, extents.z ) );
    float3 objectError = c0 * abs( a ) + c1 * extent;
    float3 translation = float3( objectToWorld[0][3], objectToWorld[1][3], objectToWorld[2][3] );
    float3 worldError = c1 * mul( abs( ( float3x3 )objectToWorld ), abs( objectPosition ) ) + c2 * abs( translation );
    objectError += c2 * mul( abs( worldToObject ), float4( abs( worldPosition ), 1.0 ) );

    position = worldPosition;
    error = worldError + mul( abs( ( float3x3 )objectToWorld ), objectError );

    float3 transformedNormal = mul( cross( edge1, edge2 ), ( float3x3 )worldToObject );
    normal = normalize( transformedNormal );
}

// Last frame's world position of a hit, for the denoisers' motion. The history buffer
// (RayTracingModule::CapturePositionHistory) holds
//
//   [ object-to-world rows, 3 float4 per instance ][ object-space position per packed vertex ]
//
// so the previous position is M_previous * ( u a + v b + w c ) with this frame's
// triangle indices: an instance that moved reprojects through its old transform.
// GPU-deformed shapes keep their previous positions beside the current ones in mDeformed.
// Static arena shapes and clusters never deform, so their current positions stand in for the previous ones.
float3 GetPreviousHitPosition( uint64_t history, uint instance, uint triangle, float2 barycentrics ) {
    InstanceRecord record = LoadInstanceRecord( instance );
    uint3 indices = LoadInstanceTriangle( record, triangle );
    float3 weights = GetHitWeights( record, barycentrics );

    uint64_t rows = history + instance * 3 * sizeof( float4 );
    uint64_t positions = history + ( GetSceneData().mInstanceCount * 3 + record.mHistoryVertex ) * sizeof( float4 );

    float3 local;
    if ( IsDeformedInstance( record ) ) {
        uint64_t previous = Parameters.mDeformed + record.mHistoryVertex * sizeof( float4 );
        local = LoadBufferValue<float4>( previous, indices.x * sizeof( float4 ) ).xyz * weights.x +
                LoadBufferValue<float4>( previous, indices.y * sizeof( float4 ) ).xyz * weights.y +
                LoadBufferValue<float4>( previous, indices.z * sizeof( float4 ) ).xyz * weights.z;
    }
    else if ( IsArenaInstance( record ) || IsClusterInstance( record ) ) {
        local = LoadInstancePosition( record, indices.x ) * weights.x +
                LoadInstancePosition( record, indices.y ) * weights.y +
                LoadInstancePosition( record, indices.z ) * weights.z;
    }
    else {
        local = LoadBufferValue<float4>( positions, indices.x * sizeof( float4 ) ).xyz * weights.x +
                LoadBufferValue<float4>( positions, indices.y * sizeof( float4 ) ).xyz * weights.y +
                LoadBufferValue<float4>( positions, indices.z * sizeof( float4 ) ).xyz * weights.z;
    }

    float3x4 objectToWorld = float3x4( LoadBufferValue<float4>( rows, 0 ),
        LoadBufferValue<float4>( rows, sizeof( float4 ) ),
        LoadBufferValue<float4>( rows, 2 * sizeof( float4 ) ) );

    return mul( objectToWorld, float4( local, 1.0 ) );
}

// A material's hot block; its sections ( layers, volume, transforms, gradient, graph ) are read
// from the stored record on demand ( MaterialParameters.slang's loaders ).
MaterialParameters LoadRayMaterial( uint index ) {
    return LoadMaterial( Parameters.mData + sizeof( SceneRecord ), index );
}

// PBRT offsets outside the position's uncertainty interval, then rounds outward.
// https://pbr-book.org/4ed/Shapes/Managing_Rounding_Error
float NextFloat( float value, bool shouldRoundUp ) {
    if ( isinf( value ) && ( shouldRoundUp == ( value > 0.0 ) ) ) {
        return value;
    }
    if ( value == 0.0 ) {
        return asfloat( shouldRoundUp ? 1u : 0x80000001u );
    }

    uint bits = asuint( value );
    return asfloat( shouldRoundUp == ( value > 0.0 ) ? bits + 1u : bits - 1u );
}

float3 OffsetRayOrigin( float3 position, float3 error, float3 normal, float3 direction ) {
    float3 offset = dot( abs( normal ), error ) * normal;
    if ( dot( direction, normal ) < 0.0 ) {
        offset = -offset;
    }

    float3 origin = position + offset;
    for ( uint axis = 0; axis < 3; ++axis ) {
        if ( offset[axis] != 0.0 ) {
            origin[axis] = NextFloat( origin[axis], offset[axis] > 0.0 );
        }
    }
    return origin;
}
