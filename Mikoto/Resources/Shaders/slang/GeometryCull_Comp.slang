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

// Instance culling: one thread per ( instance slot, view ). A visible instance takes the
// next place of its draw ( atomic instanceCount ) and writes its slot there:
//
//   place = InterlockedAdd( commands[ draw ].instanceCount, 1 )
//   list[ commands[ draw ].firstInstance + place ] = slot
//
// so every surviving draw stays instanced and no per-instance command exists.
//
// Camera, two-phase occlusion ( after vk_lod_clusters' raster_twopass_culling ):
//   seed      frustum and visible last frame
//   final     frustum and not occluded by this frame's seed Hi-Z; also writes the recovery
//             stream ( final minus seed ) and this frame's visibility history
//
// The camera's last cull ( final, or camera without occlusion ) also counts what it tested,
// what lay inside the frustum, what the Hi-Z hid and what is drawn, for the statistics.
// Light views: the instance's light draw; static instances pick a shadow LOD.
// Extra camera views: the instance's camera draw, vertex path only.
// https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md

#include "base/Geometry_Types.slang"
#include "base/GeometryOcclusion_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) hiZLevels;

static const uint kCullModeCamera = 0;
static const uint kCullModeSeed = 1;
static const uint kCullModeFinal = 2;
static const uint kCullModeLight = 3;
static const uint kCullModeView = 4;// extra camera-table views ( clip-plane captures ): frustum only

struct CullParameters {
    uint64_t mScene;
    uint64_t mViews;        // GeometryCullView per view
    uint64_t mDraws;        // GeometryDrawRecord of the draw set
    uint64_t mCommands;     // working commands; view v starts at v * mCommandStride
    uint64_t mInstances;    // instance lists ( firstInstance already includes the view base )
    uint64_t mRecovery;     // final mode: recovery commands ( instances follow the same layout )
    uint64_t mRecoveryInstances;
    uint64_t mHistory;      // u32 per slot: visible last frame
    uint64_t mJobs;         // mesh path: per class a 32-byte header then GeometryMeshletJob[ mJobCapacity ], 0 = vertex path
    uint64_t mJobCounts;    // u32 per class
    uint64_t mRecoveryJobs;
    uint64_t mRecoveryJobCounts;
    uint64_t mStatistics;   // camera culling counters ( kGeometryCullStatistic* ), 0 = not counted
    uint mSlotCount;
    uint mMode;
    uint mCommandStride;    // commands per view
    uint mJobCapacity;      // jobs per class region
};
MKT_DECLARE_PUSH_CONSTANT( CullParameters, parameters );

// Box against the inward planes ( six frustum planes, plus the clip plane when enabled ). A box
// is outside when its nearest corner is behind any plane, with a scale-aware tolerance.
bool IsInsideView( GeometryInstanceRecord record, GeometryCullView view ) {
    if ( ( record.mFlags & kGeometryCullableBit ) == 0 ) {
        return true;
    }

    uint first = ( view.mFlags & kGeometryCullFrustumBit ) != 0 ? 0 : 6;
    uint last = ( view.mFlags & kGeometryCullClipPlaneBit ) != 0 ? 7 : 6;

    for ( uint index = first; index < last; ++index ) {
        float4 plane = view.mPlanes[index];
        float distance = dot( plane.xyz, record.mCenter ) + plane.w;
        float radius = dot( abs( plane.xyz ), record.mExtent );
        float tolerance = 1e-5 * ( dot( abs( plane.xyz ), abs( record.mCenter ) ) + abs( plane.w ) + radius + 1.0 );

        if ( distance + radius < -tolerance ) {
            return false;
        }
    }

    return true;
}

// Hi-Z test: pick the level whose 2x2 footprint covers the whole projected rectangle and
// compare the box's nearest depth with the farthest depth of those four texels.
bool IsOccluded( GeometryInstanceRecord record, GeometryHiZFrame hiZ ) {
    if ( hiZ.mEnabled == 0 || ( record.mFlags & kGeometryCullableBit ) == 0 ) {
        return false;
    }

    OcclusionFrame frame;
    frame.mViewProjection = hiZ.mViewProjection;
    frame.mDimensions = hiZ.mDimensions;
    frame.mLevelCount = hiZ.mLevelCount;
    frame.mEnabled = hiZ.mEnabled;

    OcclusionBounds bounds;
    bounds.mCenter = float4( record.mCenter, 0.0 );
    bounds.mExtent = float4( record.mExtent, 1.0 );

    uint2 minimumPixel;
    uint2 maximumPixel;
    float nearestDepth;
    if ( !GetOcclusionRectangle( bounds, frame, minimumPixel, maximumPixel, nearestDepth ) ) {
        return false;
    }

    uint2 extent = maximumPixel - minimumPixel + 1;
    uint level = min( uint( ceil( log2( float( max( extent.x, extent.y ) ) ) ) ), hiZ.mLevelCount - 1 );
    uint2 first = minimumPixel >> level;
    uint2 last = maximumPixel >> level;
    uint texture = hiZ.mLevels[level];

    float depth = hiZLevels[NonUniformResourceIndex( texture )].Load( int3( first, 0 ) );
    depth = max( depth, hiZLevels[NonUniformResourceIndex( texture )].Load( int3( uint2( last.x, first.y ), 0 ) ) );
    depth = max( depth, hiZLevels[NonUniformResourceIndex( texture )].Load( int3( uint2( first.x, last.y ), 0 ) ) );
    depth = max( depth, hiZLevels[NonUniformResourceIndex( texture )].Load( int3( last, 0 ) ) );

    return nearestDepth > depth + kHiZDepthBias;
}

// Shadow LOD: the coarsest level whose object-space error stays under the allowed texel error.
// The object's projected scale is bounded over its whole box ( MeshRenderData::GetShadowLod ):
//
//   s = max_axis ( |row_axis| + ndc_max |row_w| ) / w_min * resolution / 2
uint SelectShadowLod( GeometrySceneRecord scene, GeometryMeshRecord mesh, float4x4 localToClip, GeometryCullView view ) {
    if ( view.mShadowError <= 0.0 || mesh.mShadowLodCount < 2 ) {
        return 0;
    }

    float4 center = mul( localToClip, float4( mesh.mCenter, 1.0 ) );
    float3 rowW = float3( localToClip[3][0], localToClip[3][1], localToClip[3][2] );
    float minimumW = center.w - dot( abs( rowW ), mesh.mExtent );

    if ( minimumW <= 0.0 ) {
        return 0;
    }

    float projectedScale = 0.0;
    for ( uint axis = 0; axis < 2; ++axis ) {
        float3 row = float3( localToClip[axis][0], localToClip[axis][1], localToClip[axis][2] );
        float maximumNdc = ( abs( center[axis] ) + dot( abs( row ), mesh.mExtent ) ) / minimumW;
        projectedScale = max( projectedScale, ( length( row ) + maximumNdc * length( rowW ) ) / minimumW );
    }

    projectedScale *= float( view.mShadowResolution ) * 0.5;

    uint selected = 0;
    for ( uint level = 1; level < mesh.mShadowLodCount; ++level ) {
        GeometryShadowLod lod = LoadBufferValue<GeometryShadowLod>( scene.mShadowLods, ( mesh.mShadowLodOffset + level ) * sizeof( GeometryShadowLod ) );

        if ( lod.mError * projectedScale > view.mShadowError ) {
            break;
        }

        selected = level;
    }

    return selected;
}

void CountStatistic( uint statistic ) {
    if ( parameters.mStatistics != 0 ) {
        InterlockedAddBufferUint( parameters.mStatistics, statistic * sizeof( uint ), 1u );
    }
}

// Appends the slot to its draw in a command array, or to the meshlet jobs of its class.
// The final stream keeps the vertex-path list of every class as well: contours, wireframe,
// picking and the other vertex-only consumers draw it while the main passes use the jobs.
void Emit( uint64_t commands, uint64_t instances, uint64_t jobs, uint64_t jobCounts,
    uint drawIndex, GeometryDrawRecord draw, uint slot, GeometryMeshRecord mesh, bool vertexList ) {
    if ( jobs != 0 && draw.mClass != kGeometryClassBlend ) {
        // Task-shader path: one job per 32 meshlets of the instance.
        uint jobCount = ( mesh.mMeshletCount + kGeometryTaskMeshlets - 1 ) / kGeometryTaskMeshlets;
        uint first = InterlockedAddBufferUint( jobCounts, draw.mClass * sizeof( uint ), jobCount );

        for ( uint job = 0; job < jobCount && first + job < parameters.mJobCapacity; ++job ) {
            GeometryMeshletJob value;
            value.mInstance = slot;
            value.mFirstMeshlet = job * kGeometryTaskMeshlets;
            uint64_t region = jobs + uint64_t( draw.mClass ) * GetGeometryJobRegionBytes( parameters.mJobCapacity ) + kGeometryJobHeaderBytes;
            ( ( RWBufferReference<GeometryMeshletJob> )region )[first + job] = value;
        }

        if ( !vertexList ) {
            return;
        }
    }

    uint offset = drawIndex * sizeof( DrawIndexedIndirectCommand );
    uint place = InterlockedAddBufferUint( commands, offset + 4, 1u );

    if ( place < draw.mCapacity ) {
        uint firstInstance = LoadBufferValue<uint>( commands, offset + 16 );
        ( ( RWBufferReference<uint> )instances )[firstInstance + place] = slot;
    }
}

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint slot = thread.x;
    uint viewIndex = thread.y;

    if ( slot >= parameters.mSlotCount ) {
        return;
    }

    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );

    if ( ( record.mFlags & kGeometryLiveBit ) == 0 ) {
        return;
    }

    GeometryCullView view = LoadBufferValue<GeometryCullView>( parameters.mViews, viewIndex * sizeof( GeometryCullView ) );
    uint64_t commands = parameters.mCommands + viewIndex * parameters.mCommandStride * sizeof( DrawIndexedIndirectCommand );
    GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, record.mMesh );

    if ( parameters.mMode == kCullModeLight ) {
        // Mesh decals cast no shadow; their light draw is invalid.
        if ( ( record.mFlags & kGeometryDecalMeshBit ) != 0 ) {
            return;
        }

        // Position-only views draw only the static and cached paths.
        bool isStatic = ( record.mFlags & kGeometryStaticBit ) != 0 && GetGeometryAlphaMode( record.mFlags ) == kGeometryClassOpaque;
        bool isOpaque = GetGeometryAlphaMode( record.mFlags ) == kGeometryClassOpaque;

        if ( ( view.mFlags & kGeometryCullOpaqueOnlyBit ) != 0 && !isOpaque ) {
            return;
        }

        if ( ( view.mFlags & kGeometryCullPositionOnlyBit ) != 0 && !isOpaque ) {
            return;
        }

        if ( !IsInsideView( record, view ) ) {
            return;
        }

        uint drawIndex = record.mLightDraw;
        uint lod = 0;

        if ( isStatic && ( view.mFlags & kGeometryCullShadowLodBit ) != 0 ) {
            float4x4 localToClip = mul( view.mViewProjection, LoadGeometryTransform( scene, slot ) );
            lod = SelectShadowLod( scene, mesh, localToClip, view );
            drawIndex += lod;
        }

        // The entry carries the LOD, so the shadow vertex shader offsets the caster by its error.
        GeometryDrawRecord draw = LoadBufferValue<GeometryDrawRecord>( parameters.mDraws, drawIndex * sizeof( GeometryDrawRecord ) );
        Emit( commands, parameters.mInstances, 0, 0, drawIndex, draw, slot | ( lod << kGeometryDrawLodShift ), mesh, true );
        return;
    }

    // DBuffer mesh decals have no camera draw: the DecalModule draws them itself. Shadow-only instances
    // have none either.
    if ( ( record.mFlags & ( kGeometryDecalBufferBit | kGeometryShadowOnlyBit ) ) != 0 ) {
        return;
    }

    // Baked reflection probe captures draw only actors marked Static, so moving props leave no ghost.
    if ( ( view.mFlags & kGeometryCullStaticActorsBit ) != 0 && ( record.mFlags & kGeometryActorStaticBit ) == 0 ) {
        return;
    }

    GeometryDrawRecord draw = LoadBufferValue<GeometryDrawRecord>( parameters.mDraws, record.mCameraDraw * sizeof( GeometryDrawRecord ) );
    bool inside = IsInsideView( record, view );

    if ( parameters.mMode == kCullModeView ) {
        if ( inside ) {
            Emit( commands, parameters.mInstances, 0, 0, record.mCameraDraw, draw, slot, mesh, true );
        }

        return;
    }

    if ( parameters.mMode == kCullModeCamera ) {
        CountStatistic( kGeometryCullStatisticCandidates );

        if ( inside ) {
            CountStatistic( kGeometryCullStatisticInside );
            CountStatistic( kGeometryCullStatisticVisible );
            Emit( commands, parameters.mInstances, parameters.mJobs, parameters.mJobCounts, record.mCameraDraw, draw, slot, mesh, true );
        }

        return;
    }

    RWBufferReference<uint> history = ( RWBufferReference<uint> )parameters.mHistory;
    bool wasVisible = ( view.mFlags & kGeometryCullHistoryBit ) != 0 ? history[slot] != 0 : true;

    if ( parameters.mMode == kCullModeSeed ) {
        // Prediction only: the final pass retests every candidate against current depth.
        if ( inside && wasVisible ) {
            Emit( commands, parameters.mInstances, parameters.mJobs, parameters.mJobCounts, record.mCameraDraw, draw, slot, mesh, false );
        }

        return;
    }

    // Final: the seed drew ( inside && wasVisible ) already.
    GeometryHiZFrame hiZ = LoadBufferValue<GeometryHiZFrame>( view.mHiZFrame, 0 );
    bool visible = inside && !IsOccluded( record, hiZ );
    history[slot] = visible ? 1u : 0u;

    CountStatistic( kGeometryCullStatisticCandidates );

    if ( inside ) {
        CountStatistic( kGeometryCullStatisticInside );
        CountStatistic( visible ? kGeometryCullStatisticVisible : kGeometryCullStatisticOccluded );
    }

    if ( !visible ) {
        return;
    }

    Emit( commands, parameters.mInstances, parameters.mJobs, parameters.mJobCounts, record.mCameraDraw, draw, slot, mesh, true );

    if ( !wasVisible ) {
        Emit( parameters.mRecovery, parameters.mRecoveryInstances, parameters.mRecoveryJobs, parameters.mRecoveryJobCounts, record.mCameraDraw, draw, slot, mesh, false );
    }
}
