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

// Instance culling: one thread per instance of every partition that a view may see
// ( GeometryPartitions_Comp ). A visible instance takes the next place of its draw ( atomic
// instanceCount ) and writes its slot there:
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
// Light views: the instance's light draw. Extra camera views: its camera draw, vertex path only.
// In every view an instance takes the coarsest level of detail whose error stays under the view's
// limit, or whose height on the screen, where a level has one set by hand. Each level has its own
// draw behind the full mesh's.
// https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md

#include "base/GeometryCulling.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Geometry_Types.slang"
#include "base/ImpostorShare.slang"
#include "base/Memory_Helpers.slang"

static const uint kCullModeCamera = 0;
static const uint kCullModeSeed = 1;
static const uint kCullModeFinal = 2;
static const uint kCullModeLight = 3;
static const uint kCullModeView = 4;// extra camera-table views ( clip-plane captures ): frustum only

// An instance's history: its level of detail + 1, and above it the frame it was last visible in. Whoever isn't tested,
// because its partition is out of sight, needs no word written: that frame passes by itself.
static const uint kHistoryLodMask = 15;
static const uint kHistoryFrameShift = 4;
static const uint kHistoryFrameMask = ( 1u << ( 32 - kHistoryFrameShift ) ) - 1;
static const float kLodSwitchFraction = 0.8;// of the allowed error, before a coarser level is taken

struct CullParameters {
    uint64_t mScene;
    uint64_t mViews;        // GeometryCullView per view
    uint64_t mDraws;        // GeometryDrawRecord of the draw set
    uint64_t mCommands;     // working commands; view v starts at v * mCommandStride
    uint64_t mInstances;    // instance lists ( firstInstance already includes the view base )
    uint64_t mRecovery;     // final mode: recovery commands ( instances follow the same layout )
    uint64_t mRecoveryInstances;
    uint64_t mPartitions;   // the partitions to test, an entry for each group
    uint64_t mJobs;         // mesh path: per class a 32-byte header then GeometryMeshletJob[ mJobCapacity ], 0 = vertex path
    uint64_t mJobCounts;    // u32 per class
    uint64_t mRecoveryJobs;
    uint64_t mRecoveryJobCounts;
    uint64_t mStatistics;   // camera culling counters ( kGeometryCullStatistic* ), 0 = not counted
    uint64_t mImpostors;    // camera views: the cards to draw ( kGeometryImpostorHeaderBytes ), 0 = always meshes
    uint mPadding;
    uint mMode;
    uint mCommandStride;    // commands per view
    uint mJobCapacity;      // jobs per class region
};
MKT_DECLARE_PUSH_CONSTANT( CullParameters, parameters );

bool IsInsideView( GeometryInstanceRecord record, GeometryCullView view ) {
    return ( record.mFlags & kGeometryCullableBit ) == 0 || IsBoxInsideView( view, record.mCenter, record.mExtent );
}

bool IsOccluded( GeometryInstanceRecord record, GeometryHiZFrame hiZ ) {
    return ( record.mFlags & kGeometryCullableBit ) != 0 && IsBoxHidden( hiZ, record.mCenter, record.mExtent );
}

// How many pixels an error of one mesh unit covers at most, bounded over the object's whole box:
//
//   s = max_axis ( ( |row_axis| + ndc_max |row_w| ) / w_min * size_axis / 2 )
//
// Zero where the box reaches behind the eye.
float GetProjectedScale( GeometryMeshRecord mesh, float4x4 localToClip, GeometryCullView view ) {
    float4 center = mul( localToClip, float4( mesh.mCenter, 1.0 ) );
    float3 rowW = float3( localToClip[3][0], localToClip[3][1], localToClip[3][2] );
    float minimumW = center.w - dot( abs( rowW ), mesh.mExtent );

    if ( minimumW <= 0.0 ) {
        return 0.0;
    }

    float2 size = float2( view.mWidth, view.mHeight );
    float projectedScale = 0.0;
    for ( uint axis = 0; axis < 2; ++axis ) {
        float3 row = float3( localToClip[axis][0], localToClip[axis][1], localToClip[axis][2] );
        float maximumNdc = ( abs( center[axis] ) + dot( abs( row ), mesh.mExtent ) ) / minimumW;
        projectedScale = max( projectedScale, ( length( row ) + maximumNdc * length( rowW ) ) / minimumW * size[axis] * 0.5 );
    }

    return projectedScale;
}

// How much of the view's height the object's box takes at most, seen from where its center is.
float GetScreenHeight( GeometryMeshRecord mesh, float4x4 localToClip ) {
    float w = mul( localToClip, float4( mesh.mCenter, 1.0 ) ).w;
    float3 row = float3( localToClip[1][0], localToClip[1][1], localToClip[1][2] );
    return w > 0.0 ? dot( abs( row ), mesh.mExtent ) / w : 1.0;
}

// Whether a level may be drawn; a share below one asks for more, on the way to a coarser one. Heights set
// by hand are for cameras: a shadow map's follows the error.
bool FitsLod( GeometryLod lod, float projectedScale, float screenHeight, float allowedError, float share ) {
    return lod.mScreenHeight > 0.0 && parameters.mMode != kCullModeLight ? screenHeight <= lod.mScreenHeight * share : lod.mError * projectedScale <= allowedError * share;
}

// An instance's level of detail: the coarsest whose error stays under the limit.
// A camera swaying across a border must not flip between two levels every frame, so an instance
// keeps last frame's level until it is clearly out: coarser only once it fits a tighter limit.
uint SelectLod( GeometrySceneRecord scene, GeometryMeshRecord mesh, uint slot, GeometryInstanceRecord record, GeometryCullView view, uint history ) {
    if ( ( record.mFlags & kGeometryLodBit ) == 0 || ( view.mFlags & kGeometryCullLodBit ) == 0 || mesh.mLodCount < 2 ) {
        return 0;
    }

    if ( view.mForcedLevel != 0 ) {
        return min( view.mForcedLevel, mesh.mLodCount ) - 1;
    }

    // A posed mesh is measured in the world, where its joints put it.
    bool isPosed = record.mPalette != 0;
    GeometryMeshRecord box = mesh;
    float4x4 localToClip = view.mViewProjection;
    if ( isPosed ) {
        box.mCenter = record.mCenter;
        box.mExtent = record.mExtent;
    }
    else {
        localToClip = mul( localToClip, LoadGeometryTransform( scene, slot ) );
    }

    float projectedScale = GetProjectedScale( box, localToClip, view ) * ( isPosed ? record.mScale : 1.0 );
    if ( projectedScale <= 0.0 ) {
        return 0;
    }

    float screenHeight = GetScreenHeight( box, localToClip );

    uint coarsest = 0;
    uint safe = 0;
    for ( uint level = 1; level < mesh.mLodCount; ++level ) {
        GeometryLod lod = LoadGeometryLod( scene, mesh, level );

        if ( !FitsLod( lod, projectedScale, screenHeight, view.mLodError, 1.0 ) ) {
            break;
        }

        coarsest = level;
        safe = FitsLod( lod, projectedScale, screenHeight, view.mLodError, kLodSwitchFraction ) ? level : safe;
    }

    uint previous = history & kHistoryLodMask;
    return previous == 0 ? coarsest : clamp( previous - 1, safe, coarsest );
}

void EmitImpostor( uint slot, float share ) {
    uint place = InterlockedAddBufferUint( parameters.mImpostors, 4, 1u );
    uint step = uint( share * float( kGeometryImpostorFadeSteps - 1 ) );
    StoreBufferValue<uint>( parameters.mImpostors, kGeometryImpostorHeaderBytes + place * sizeof( uint ), slot | ( step << kGeometryDrawLodShift ) );
}

void CountStatistic( uint statistic, uint count = 1 ) {
    if ( parameters.mStatistics != 0 ) {
        InterlockedAddBufferUint( parameters.mStatistics, statistic * sizeof( uint ), count );
    }
}

// Those of clusters are counted where they are found ( base/VirtualCulling.slang ).
void CountTriangles( GeometryMeshRecord mesh, GeometryDrawRecord draw, bool isVirtual ) {
    CountStatistic( kGeometryCullStatisticTriangles, isVirtual ? 0 : draw.mIndexCount / 3 );
    CountStatistic( kGeometryCullStatisticFullTriangles, mesh.mFullTriangles );
}

// Appends the instance ( slot and level of detail ) to its draw in a command array, or to the meshlet jobs of its class.
// The final stream keeps the vertex-path list of every class as well: contours, wireframe,
// picking and the other vertex-only consumers draw it while the main passes use the jobs.
void Emit( uint64_t commands, uint64_t instances, uint64_t jobs, uint64_t jobCounts,
    uint drawIndex, GeometryDrawRecord draw, uint entry, GeometryLod lod, bool vertexList ) {
    if ( jobs != 0 && draw.mClass != kGeometryClassBlend ) {
        // Task-shader path: one job per 32 meshlets of the instance.
        uint jobCount = ( lod.mMeshletCount + kGeometryTaskMeshlets - 1 ) / kGeometryTaskMeshlets;
        uint first = InterlockedAddBufferUint( jobCounts, draw.mClass * sizeof( uint ), jobCount );

        for ( uint job = 0; job < jobCount && first + job < parameters.mJobCapacity; ++job ) {
            GeometryMeshletJob value;
            value.mInstance = entry;
            value.mFirstMeshlet = lod.mFirstMeshlet + job * kGeometryTaskMeshlets;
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
        ( ( RWBufferReference<uint> )instances )[firstInstance + place] = entry;
    }
}

// Where the instance's meshlets at its level of detail lie.
GeometryLod LoadDrawnLod( GeometrySceneRecord scene, GeometryMeshRecord mesh, uint lod ) {
    if ( lod != 0 ) {
        return LoadGeometryLod( scene, mesh, lod );
    }

    GeometryLod full;
    full.mFirstIndex = mesh.mFirstIndex;
    full.mIndexCount = mesh.mIndexCount;
    full.mError = 0.0;
    full.mScreenHeight = 0.0;
    full.mFirstMeshlet = 0;
    full.mMeshletCount = mesh.mMeshletCount;
    return full;
}

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint lane : SV_GroupIndex, uint3 group : SV_GroupID ) {
    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    uint slot;
    uint viewIndex;
    if ( !LoadPartitionSlot( scene, parameters.mPartitions, group, lane, slot, viewIndex ) ) {
        return;
    }

    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );

    if ( ( record.mFlags & kGeometryLiveBit ) == 0 ) {
        return;
    }

    GeometryCullView view = LoadBufferValue<GeometryCullView>( parameters.mViews, viewIndex * sizeof( GeometryCullView ) );
    uint64_t commands = parameters.mCommands + viewIndex * parameters.mCommandStride * sizeof( DrawIndexedIndirectCommand );
    GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, record.mMesh );

    // Drawn as clusters by this view; the final stream keeps it for picking, outlines and the like.
    bool isVirtual = ( view.mFlags & kGeometryCullVirtualBit ) != 0 && IsVirtualInstance( view, record, mesh );

    if ( parameters.mMode == kCullModeLight ) {
        if ( isVirtual ) {
            return;
        }

        // Mesh decals cast no shadow; their light draw is invalid.
        if ( ( record.mFlags & kGeometryDecalMeshBit ) != 0 ) {
            return;
        }

        // Position-only views draw only the static and cached paths.
        bool isOpaque = GetGeometryAlphaMode( record.mFlags ) == kGeometryClassOpaque;

        if ( ( view.mFlags & kGeometryCullOpaqueOnlyBit ) != 0 && !isOpaque ) {
            return;
        }

        if ( ( view.mFlags & kGeometryCullPositionOnlyBit ) != 0 && !isOpaque ) {
            return;
        }

        if ( !IsInsideView( record, view ) || IsCasterLeftOut( scene, view, record ) ) {
            return;
        }

        bool isBounded = ( record.mFlags & kGeometryCullableBit ) != 0;
        if ( isBounded && !IsBoxOnDrawnPages( view, record.mCenter, record.mExtent ) ) {
            return;
        }

        // The entry carries the level, so the shadow vertex shader offsets the caster by its error.
        uint lod = SelectLod( scene, mesh, slot, record, view, 0 );
        uint drawIndex = record.mLightDraw + lod;
        GeometryDrawRecord draw = LoadBufferValue<GeometryDrawRecord>( parameters.mDraws, drawIndex * sizeof( GeometryDrawRecord ) );
        Emit( commands, parameters.mInstances, 0, 0, drawIndex, draw, slot | ( lod << kGeometryDrawLodShift ), LoadDrawnLod( scene, mesh, 0 ), true );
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

    // Last frame's visibility and level of detail. Seed and final cull read the same value, so
    // both draw an instance at the same level.
    RWBufferReference<uint> history = ( RWBufferReference<uint> )view.mHistory;
    bool hasHistory = view.mHistory != 0 && ( view.mFlags & kGeometryCullHistoryBit ) != 0;
    uint previous = 0;
    if ( hasHistory ) {
        previous = history[slot];
    }

    uint lod = SelectLod( scene, mesh, slot, record, view, previous );
    uint entry = slot | ( lod << kGeometryDrawLodShift );
    uint drawIndex = record.mCameraDraw + lod;
    GeometryLod level = LoadDrawnLod( scene, mesh, lod );
    GeometryDrawRecord draw = LoadBufferValue<GeometryDrawRecord>( parameters.mDraws, drawIndex * sizeof( GeometryDrawRecord ) );
    bool inside = IsInsideView( record, view );

    // The card shows the whole model, so its bounds decide whether the card is seen.
    ImpostorState impostor = GetImpostorState( scene, record, slot, view );
    bool isCard = impostor.mShare >= 1.0;
    bool hasCard = impostor.mIsCarrier && impostor.mShare > 0.0 && IsInsideView( impostor.mModel, view );

    if ( parameters.mMode == kCullModeView ) {
        if ( inside ) {
            Emit( commands, parameters.mInstances, 0, 0, drawIndex, draw, entry, level, true );
        }

        return;
    }

    if ( parameters.mMode == kCullModeCamera ) {
        CountStatistic( kGeometryCullStatisticCandidates );

        if ( hasCard ) {
            EmitImpostor( slot, impostor.mShare );
        }

        if ( inside ) {
            CountStatistic( kGeometryCullStatisticInside );
            CountStatistic( kGeometryCullStatisticVisible );

            if ( !isCard ) {
                CountTriangles( mesh, draw, isVirtual );
                Emit( commands, parameters.mInstances, parameters.mJobs, parameters.mJobCounts, drawIndex, draw, entry, level, true );
            }
        }

        return;
    }

    bool wasVisible = !hasHistory || previous >> kHistoryFrameShift == ( ( scene.mFrame - 1 ) & kHistoryFrameMask );

    if ( parameters.mMode == kCullModeSeed ) {
        // Prediction only: the final pass retests every candidate against current depth.
        if ( inside && wasVisible && !isCard && !isVirtual ) {
            Emit( commands, parameters.mInstances, parameters.mJobs, parameters.mJobCounts, drawIndex, draw, entry, level, false );
        }

        return;
    }

    // Final: the seed drew ( inside && wasVisible ) already.
    GeometryHiZFrame hiZ = LoadBufferValue<GeometryHiZFrame>( view.mHiZFrame, 0 );
    bool visible = inside && !IsOccluded( record, hiZ );
    history[slot] = ( ( visible ? scene.mFrame : scene.mFrame - 2 ) << kHistoryFrameShift ) | ( lod + 1 );

    CountStatistic( kGeometryCullStatisticCandidates );

    if ( inside ) {
        CountStatistic( kGeometryCullStatisticInside );
        CountStatistic( visible ? kGeometryCullStatisticVisible : kGeometryCullStatisticOccluded );
    }

    if ( hasCard && !IsOccluded( impostor.mModel, hiZ ) ) {
        EmitImpostor( slot, impostor.mShare );
    }

    if ( !visible || isCard ) {
        return;
    }

    CountTriangles( mesh, draw, isVirtual );
    Emit( commands, parameters.mInstances, parameters.mJobs, parameters.mJobCounts, drawIndex, draw, entry, level, true );

    if ( !wasVisible && !isVirtual ) {
        Emit( parameters.mRecovery, parameters.mRecoveryInstances, parameters.mRecoveryJobs, parameters.mRecoveryJobCounts, drawIndex, draw, entry, level, false );
    }
}
