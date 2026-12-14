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

// Jolt before anything that includes it indirectly.
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/ConvexHullBuilder.h>

#include <limits>

#include <EASTL/sort.h>

#include <Core/String.hh>

#include <Renderer/Clouds/CloudLighting.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;

    static constexpr u64 kHashOffset{ 1469598103934665603ull };
    static constexpr u64 kHashPrime{ 1099511628211ull };

    template<typename T>
    static auto HashInto( u64 hash, const T &value ) -> u64 {
        const auto *bytes{ reinterpret_cast<const ubyte *>( &value ) };

        for ( usize index{}; index < sizeof( T ); ++index ) {
            hash = ( hash ^ bytes[index] ) * kHashPrime;
        }

        return hash;
    }

    // A lightning flash outranks every scene light, and its point light grows with its radius:
    // intensity * r^2 / 100.
    static constexpr f32 kFlashPriority{ std::numeric_limits<f32>::max() };
    static constexpr f32 kFlashIntensityScale{ 0.01f };
    static constexpr f32 kSpotSourceRadius{ 0.1f };
    static constexpr f32 kMinimumPriorityDistanceSquared{ 1.0f };
    static constexpr f32 kMinimumDeterminant{ 1e-12f };

    // A local light lights the clouds when its sphere reaches any cloud box. The sphere is mapped
    // conservatively into each box's local space through the lengths of the inverse's rows.
    auto CloudsModule::PrepareLocalLighting() -> void {
        struct Candidate {
            CloudLocalLight mLight{};
            f32 mPriority{};
            u64 mGuid{};
        };

        eastl::vector<Candidate> candidates{};

        const auto add{ [&]( const CloudLocalLight &light, u64 guid, bool flash ) {
            const float3 position{ light.mPositionRange };
            const f32 radius{ light.mPositionRange.w };

            if ( radius <= 0 || light.mColorIntensity.w <= 0 || mClouds.empty() ) {
                return;
            }

            bool reaches{};

            for ( const auto &cloud: mClouds ) {
                const auto &inverse{ cloud.mRecord.mWorldToLocal };
                const float3 local{ inverse * float4{ position, 1 } };
                const float3 reach{ radius * glm::length( float3{ inverse[0][0], inverse[1][0], inverse[2][0] } ),
                    radius * glm::length( float3{ inverse[0][1], inverse[1][1], inverse[2][1] } ),
                    radius * glm::length( float3{ inverse[0][2], inverse[1][2], inverse[2][2] } ) };

                reaches |= glm::all( glm::lessThanEqual( glm::abs( local ), reach + 0.5f ) );
            }

            if ( !reaches ) {
                return;
            }

            // Brightest first, by peak channel intensity over squared distance to the camera.
            const float3 delta{ position - float3{ mFrame.mCamera } };
            const f32 brightness{ glm::max( light.mColorIntensity.x, glm::max( light.mColorIntensity.y, light.mColorIntensity.z ) ) * light.mColorIntensity.w };
            const f32 priority{ flash ? kFlashPriority : brightness / glm::max( glm::dot( delta, delta ), kMinimumPriorityDistanceSquared ) };

            candidates.push_back( { light, priority, guid } );
        } };

        for ( u32 index{}; index < mClouds.size(); ++index ) {
            const auto &record{ mClouds[index].mRecord };
            CloudLocalLight light{
                .mPositionRange = record.mLightningPositionRadius,
                .mColorIntensity = record.mLightningColorIntensity,
                .mParameters = float4{ 0, 1, 0, 0 },
                .mControl = uint4{ as<u32>( CloudLightType::ePoint ), 1, 0, 0 },
            };

            light.mColorIntensity.w *= light.mPositionRange.w * light.mPositionRange.w * kFlashIntensityScale;
            add( light, index, true );
        }

        for ( const auto [entity, tag, transform, component]: mScene->GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            const auto type{ component.GetActiveType() };

            if ( !tag.IsActive() || ( type != LightType::ePoint && type != LightType::eSpot ) ) {
                continue;
            }

            const auto world{ transform.GetWorldTransform() };
            CloudLocalLight light{ .mPositionRange = float4{ float3{ world[3] }, 0 } };

            if ( type == LightType::ePoint ) {
                const auto &source{ component.Get<PointLight>() };
                light.mPositionRange.w = source.GetRadius();
                light.mColorIntensity = float4{ source.GetColor(), source.GetIntensity() };
                light.mParameters.y = source.GetSourceRadius();
                light.mControl = uint4{ as<u32>( CloudLightType::ePoint ), source.IsShadowCaster() ? 1u : 0u, 0, 0 };
            }
            else {
                const auto &source{ component.Get<SpotLight>() };
                light.mPositionRange.w = source.GetRadius();
                light.mDirectionOuter = float4{ source.GetWorldDirection( world ), source.GetOuterCutOff() };
                light.mColorIntensity = float4{ source.GetColor(), source.GetIntensity() };
                light.mParameters = float4{ source.GetCutOff(), kSpotSourceRadius, 0, 0 };
                light.mControl = uint4{ as<u32>( CloudLightType::eSpot ), source.IsShadowCaster() ? 1u : 0u, 0, 0 };
            }

            add( light, tag.GetGuid(), false );
        }

        eastl::sort( candidates.begin(), candidates.end(), []( const auto &a, const auto &b ) {
            return a.mPriority != b.mPriority ? a.mPriority > b.mPriority : a.mGuid < b.mGuid;
        } );

        u64 hash{ kHashOffset };

        for ( usize index{}; index < glm::min<usize>( candidates.size(), kMaxCloudLocalLights ); ++index ) {
            auto light{ candidates[index].mLight };

            // Local-light mesh-shadow records follow the clouds' sun records.
            light.mControl.z = mCapacity + as<u32>( index );
            mLocalLights.push_back( light );
            hash = HashInto( hash, light );
        }

        if ( hash != mLocalLightHash || !mBolts.empty() ) {
            mFrame.mHistoryValid = 0;
        }

        mLocalLightHash = hash;
        mFrame.mLocalLightCount = as<u32>( mLocalLights.size() );
        mFrame.mBoltCount = as<u32>( mBolts.size() );
    }

    // ---------------------------------------------------------------------------------------------
    // Interactions
    // ---------------------------------------------------------------------------------------------

    // Hulls keep at most 16 vertices: at most 2 * 16 - 4 = 28 faces, within the 32 planes.
    static constexpr i32 kHullMaxVertices{ 16 };
    static constexpr f32 kHullTolerance{ 1e-3f };
    static constexpr f32 kMinimumHullExtent{ 1e-4f };

    // The hull of an entity's mesh collision vertices, cached until the mesh changes.
    auto CloudsModule::GetHull( entt::entity entity, u64 guid ) -> const CloudHull * {
        const auto *mesh{ mScene->GetRegistry().try_get<scene::MeshComponent>( entity ) };

        if ( !mesh || !mesh->GetMesh() ) {
            return nullptr;
        }

        const auto &vertices{ mesh->GetMesh()->GetCollisionVertices() };

        if ( vertices.size() < 4 ) {
            return nullptr;
        }

        auto &hull{ mHulls[guid] };

        if ( hull.mSource == mesh->GetMesh() && hull.mVertexCount == vertices.size() ) {
            return hull.mPlanes.empty() ? nullptr : &hull;
        }

        hull = CloudHull{ .mSource = mesh->GetMesh(), .mVertexCount = vertices.size() };
        hull.mMinimum = float3{ std::numeric_limits<f32>::max() };
        hull.mMaximum = float3{ std::numeric_limits<f32>::lowest() };

        JPH::ConvexHullBuilder::Positions positions{};
        positions.reserve( vertices.size() );

        for ( const auto &vertex: vertices ) {
            positions.push_back( JPH::Vec3{ vertex.x, vertex.y, vertex.z } );
            hull.mMinimum = glm::min( hull.mMinimum, vertex );
            hull.mMaximum = glm::max( hull.mMaximum, vertex );
        }

        // Jolt's quickhull ( Barber, Dobkin and Huhdanpaa, "The Quickhull Algorithm for Convex
        // Hulls", ACM TOMS 1996 ): each face gives a plane n.x = n.centroid.
        JPH::ConvexHullBuilder builder{ positions };
        const char *error{};

        if ( builder.Initialize( kHullMaxVertices, kHullTolerance, error ) == JPH::ConvexHullBuilder::EResult::Success ) {
            for ( const auto *face: builder.GetFaces() ) {
                if ( face->mRemoved || hull.mPlanes.size() >= kMaxCloudHullPlanes || face->mNormal.LengthSq() <= 0.0f ) {
                    continue;
                }

                const JPH::Vec3 normal{ face->mNormal.Normalized() };
                hull.mPlanes.push_back( float4{ normal.GetX(), normal.GetY(), normal.GetZ(), normal.Dot( face->mCentroid ) } );
            }
        }

        return hull.mPlanes.empty() ? nullptr : &hull;
    }

    // Interaction shapes overlapping the clouds' bounds, in GUID order, at most 64.
    auto CloudsModule::PrepareInteractions() -> void {
        const auto &registry{ mScene->GetRegistry() };
        eastl::vector<entt::entity> entities{};

        for ( const auto [entity, tag, transform, interaction]: registry.view<scene::TagComponent, scene::TransformComponent, scene::CloudInteractionComponent>().each() ) {
            if ( tag.IsActive() && interaction.IsEnabled() && interaction.GetStrength() > 0 ) {
                entities.push_back( entity );
            }
        }

        eastl::sort( entities.begin(), entities.end(), [&]( auto a, auto b ) {
            return registry.get<scene::TagComponent>( a ).GetGuid() < registry.get<scene::TagComponent>( b ).GetGuid();
        } );

        u64 hash{ kHashOffset };

        for ( const auto entity: entities ) {
            if ( mInteractions.size() == kMaxCloudInteractions ) {
                break;
            }

            const auto &interaction{ registry.get<scene::CloudInteractionComponent>( entity ) };
            const auto guid{ registry.get<scene::TagComponent>( entity ).GetGuid() };
            const auto entityWorld{ registry.get<scene::TransformComponent>( entity ).GetWorldTransform() };
            const bool hullShape{ interaction.GetShape() == CloudInteractionShape::eConvexHull };
            const CloudHull *hull{ hullShape ? GetHull( entity, guid ) : nullptr };

            if ( hullShape && !hull ) {
                continue;
            }

            // A hull's box is its mesh's bounds; the other shapes fill a box of their dimensions.
            const float3 center{ hull ? ( hull->mMinimum + hull->mMaximum ) * 0.5f : float3{ 0 } };
            const float3 size{ hull ? glm::max( hull->mMaximum - hull->mMinimum, float3{ kMinimumHullExtent } ) : interaction.GetDimensions() };
            const auto world{ entityWorld * glm::translate( float4x4{ 1 }, center ) * glm::scale( float4x4{ 1 }, size ) };

            if ( glm::abs( glm::determinant( world ) ) < kMinimumDeterminant ) {
                continue;
            }

            const float3 position{ world[3] };
            const float3 extent{ ( glm::abs( float3{ world[0] } ) + glm::abs( float3{ world[1] } ) + glm::abs( float3{ world[2] } ) ) * 0.5f };

            if ( glm::any( glm::lessThan( position + extent, float3{ mFrame.mBoundsMin } ) ) || glm::any( glm::greaterThan( position - extent, float3{ mFrame.mBoundsMax } ) ) ) {
                continue;
            }

            CloudInteractionRecord record{
                .mWorldToLocal = glm::inverse( world ),
                .mParameters = float4{ as<f32>( interaction.GetShape() ), interaction.GetStrength(), interaction.GetFeather(), 0 },
            };

            // Mesh-space planes n.q = d become unit-box planes through q = center + size p:
            // ( n size ).p = d - n.center, rescaled to a unit normal.
            if ( hull ) {
                record.mHullPlanes = mHullPlanes.size() * sizeof( float4 );
                record.mParameters.w = as<f32>( hull->mPlanes.size() );

                for ( const auto &plane: hull->mPlanes ) {
                    const float3 normal{ float3{ plane } * size };
                    const f32 length{ glm::length( normal ) };
                    mHullPlanes.push_back( float4{ normal / length, ( plane.w - glm::dot( float3{ plane }, center ) ) / length } );
                }

                hash = HashInto( hash, hull->mPlanes.size() );
            }

            mInteractions.push_back( record );
            hash = HashInto( hash, record.mWorldToLocal );
            hash = HashInto( hash, record.mParameters );
        }

        if ( hash != mInteractionHash ) {
            mFrame.mHistoryValid = 0;
            mResetLighting = true;
            mShadowReset = true;
            mFrame.mResetLighting = 1;
        }

        mInteractionHash = hash;
        mFrame.mInteractionCount = as<u32>( mInteractions.size() );
    }

    // ---------------------------------------------------------------------------------------------
    // Mesh shadows for the clouds
    // ---------------------------------------------------------------------------------------------

    // Frames a mesh-shadow map is reused before it is redrawn, for moving casters.
    static constexpr u32 kMeshShadowRefreshFrames{ 8 };

    // Depth biases: sun maps in their depth units, local maps relative to the light's range.
    static constexpr f32 kSunShadowBias{ 0.05f };
    static constexpr f32 kLocalShadowBias{ 0.01f };

    auto CloudsModule::RegisterMeshLighting( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<CloudsModuleInfo>() };

        // New graph textures hold no depth yet.
        mShadowCache.assign( ( mCapacity + kMaxCloudLocalLights ) * kCloudCubeFaces, ShadowCacheEntry{} );

        const auto buffer{ [&]( cstr name, usize size ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( size )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        } };

        info.mLocalLights = buffer( "Clouds_LocalLights", kMaxCloudLocalLights * sizeof( CloudLocalLight ) );
        info.mMeshShadows = buffer( "Clouds_MeshShadows", ( mCapacity + kMaxCloudLocalLights ) * sizeof( CloudMeshShadow ) );
        info.mBolts = buffer( "Clouds_Bolts", kMaxCloudBoltSegments * sizeof( CloudBoltSegment ) );

        const auto map{ [&]( const eastl::string &name, u32 size ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name.c_str() )
                .SetWidth( size )
                .SetHeight( size )
                .SetFormat( Format::eD32 )
                .SetUsage( TextureUsageFlagsBits::DepthTarget | TextureUsageFlagsBits::ShaderResource ) );
        } };

        for ( u32 index{}; index < mCapacity; ++index ) {
            info.mSunMaps[index] = map( string::Format( "Clouds_SunMesh_{}", index ), kCloudSunMapSize );
        }

        for ( u32 light{}; light < kMaxCloudLocalLights; ++light ) {
            for ( u32 face{}; face < kCloudCubeFaces; ++face ) {
                info.mLocalMaps[light][face] = map( string::Format( "Clouds_LocalMesh_{}_{}", light, face ), kCloudLocalMapSize );
            }
        }

        {
            auto task{ FGTask::Transfer( "Pass_Clouds_LightUpload" ) };

            for ( const auto handle: { info.mFrame, info.mLocalLights, info.mMeshShadows, info.mBolts } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                UploadMeshLighting( ctx, b );
            } ) );
        }

        // Every redrawn map is a view of one GPU caster cull; UploadMeshLighting picks the views.
        mCasters.Register( graph, "Clouds_Casters", mCapacity + kMaxCloudLocalLights * kCloudCubeFaces, GeometryDrawSet::eLight, info.mMeshShadows );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            views.assign( mCasterViews.begin(), mCasterViews.end() );
        } );

        // Sun maps store projected z, so they need no depth export and keep early depth.
        const auto pipelines{ CreateShadowCasterPipelines( graph, "Clouds_MeshShadow" ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto task{ FGTask::Raster( "Pass_Clouds_MeshShadows" ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            task.DepthAttachment( info.mSunMaps[index] );
        }

        for ( const auto &faces: info.mLocalMaps ) {
            for ( const auto handle: faces ) {
                task.DepthAttachment( handle );
            }
        }

        task.Reads( FGPipelineStage::eVertexShader, info.mMeshShadows )
            .IndexBuffer( scene.mIndexBuffer )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer );

        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
        mCasters.Use( task, FGPipelineStage::eVertexShader );

        graph.AddTask( task.Executes( [this, pipelines]( RasterContext &ctx, Blackboard &b ) {
            if ( !mGeometry ) {
                return;
            }

            const auto &scene{ b.Get<GeometrySceneInfo>() };
            const auto &info{ b.Get<CloudsModuleInfo>() };

            ShadowDrawParameters parameters{
                .mRecords = ctx.GetAddress( info.mMeshShadows ),
                .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
            };

            for ( const auto &view: mShadowViews ) {
                if ( !view.mRender ) {
                    continue;
                }

                parameters.mRecord = view.mRecord;
                parameters.mFace = view.mFace;

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ 0, as<i32>( view.mSize ), 0, as<i32>( view.mSize ) } )
                    .AddDepthTarget( view.mTarget, LoadOp::eClear ) );
                ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, f32( view.mSize ), 0, f32( view.mSize ), 0, 1 } ) );

                // Records below the capacity are sun maps; local lights store radial depth.
                ( void )DrawShadowCasters( ctx, scene, mCasters, view.mView, pipelines, view.mRecord < mCapacity, parameters );
                ctx.EndRender();
            }
        } ) );

        RegisterLocalLighting( graph );
    }

    auto CloudsModule::UploadMeshLighting( TransferContext &ctx, Blackboard &b ) -> void {
        const auto &info{ b.Get<CloudsModuleInfo>() };
        const auto casterRevision{ mGeometry ? mGeometry->GetContentRevision() : u64{} };

        mMeshShadows.assign( mCapacity + kMaxCloudLocalLights, CloudMeshShadow{} );
        mShadowViews.clear();
        mCasterViews.clear();

        const auto add{ [&]( u32 record, u32 face, FGTextureHandle target, u32 size ) {
            auto &shadow{ mMeshShadows[record] };
            shadow.mTextureIDs[face] = ctx.GetSRV( target );
            ShadowView view{ .mTarget = target, .mRecord = record, .mFace = face, .mSize = size };

            auto &cache{ mShadowCache[record * kCloudCubeFaces + face] };
            const bool reusable{ cache.mValid && cache.mViewProjection == shadow.mViewProjection[face] && cache.mCasterRevision == casterRevision &&
                                 cache.mAge < kMeshShadowRefreshFrames };

            if ( reusable ) {
                ++cache.mAge;
                view.mRender = false;
            }
            else if ( !mGeometry ) {
                // Nothing is drawn without geometry, so nothing is cached either.
                cache = ShadowCacheEntry{};
            }
            else {
                cache = ShadowCacheEntry{ .mViewProjection = shadow.mViewProjection[face], .mCasterRevision = casterRevision, .mValid = true };
            }

            if ( view.mRender && mGeometry ) {
                view.mView = as<u32>( mCasterViews.size() );
                mCasterViews.push_back( MakeGeometryCullView( shadow.mViewProjection[face] ) );
            }

            mShadowViews.push_back( view );
        } };

        for ( u32 index{}; index < mClouds.size(); ++index ) {
            const auto &record{ mClouds[index].mRecord };

            if ( ( record.mFlags & kCloudReceivesShadows ) == 0 ) {
                continue;
            }

            auto &shadow{ mMeshShadows[index] };
            shadow.mFaceCount = 1;
            shadow.mViewProjection[0] = BuildCloudSunShadow( record.mLocalToWorld, float3{ mFrame.mSunDirection }, kCloudSunMapSize, mSettings.mMaxDistance );

            // The bias is in projected depth: scale a fixed distance by the matrix's depth row.
            const auto &matrix{ shadow.mViewProjection[0] };
            shadow.mBias.x = kSunShadowBias * glm::length( float3{ matrix[0].z, matrix[1].z, matrix[2].z } );

            add( index, 0, info.mSunMaps[index], kCloudSunMapSize );
        }

        for ( u32 index{}; index < mLocalLights.size(); ++index ) {
            const auto &light{ mLocalLights[index] };

            if ( light.mControl.y == 0 ) {
                continue;
            }

            const bool point{ light.mControl.x == as<u32>( CloudLightType::ePoint ) };
            const u32 record{ mCapacity + index };
            auto &shadow{ mMeshShadows[record] };
            shadow.mLightType = as<i32>( light.mControl.x );
            shadow.mPositionRange = light.mPositionRange;
            shadow.mFaceCount = point ? kCloudCubeFaces : 1;
            shadow.mBias.x = kLocalShadowBias / light.mPositionRange.w;

            for ( u32 face{}; face < shadow.mFaceCount; ++face ) {
                shadow.mViewProjection[face] = BuildCloudLocalShadow( float3{ light.mPositionRange }, float3{ light.mDirectionOuter }, light.mPositionRange.w,
                    light.mDirectionOuter.w, face, point );
                add( record, face, info.mLocalMaps[index][face], kCloudLocalMapSize );
            }
        }

        if ( mGeometry ) {
            if ( casterRevision != mCasterRevision ) {
                mFrame.mHistoryValid = 0;
            }

            mCasterRevision = casterRevision;
        }

        ctx.Upload( info.mFrame, 0, &mFrame, sizeof( mFrame ) );
        ctx.Upload( info.mMeshShadows, 0, mMeshShadows.data(), mMeshShadows.size() * sizeof( CloudMeshShadow ) );

        if ( !mLocalLights.empty() ) {
            ctx.Upload( info.mLocalLights, 0, mLocalLights.data(), mLocalLights.size() * sizeof( CloudLocalLight ) );
        }

        if ( !mBolts.empty() ) {
            ctx.Upload( info.mBolts, 0, mBolts.data(), mBolts.size() * sizeof( CloudBoltSegment ) );
        }
    }

    // Matches CloudsParameters in Clouds_Common.slang.
    struct CloudLightParameters {
        SPointer mFrame{};
        SPointer mCamera{};
        u32 mOutput{};
        u32 mMetadata{};
        u32 mInput{};
        u32 mInputMetadata{};
        u32 mHistory{};
        u32 mHistoryMetadata{};
        u32 mDepth{};
        u32 mVolume{};
    };

    static constexpr u32 kLocalCacheDivisor{ 4 };
    static constexpr u32 kBoltVertices{ 6 };// One quad per segment, two triangles.
    static constexpr u32 kVolumeGroupSide{ 4 };

    auto CloudsModule::RegisterLocalLighting( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_LocalLightingPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsLocalLighting_Comp.slang", FGStageType::eCompute ) ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto &info{ graph.GetData<CloudsModuleInfo>() };
            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };
            auto task{ FGTask::Compute( string::Format( "Pass_Clouds_LocalLighting_{}", index ) ) };

            for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mHullPlanes, info.mPaths, info.mLocalLights, info.mMeshShadows, info.mDistanceFields,
                      terrain.mVertices, terrain.mSamplingRecords, terrain.mHeightBounds } ) {
                task.Reads( handle );
            }

            for ( const auto handle: { info.mDetailNoise, info.mShapeNoise, info.mWeatherMap } ) {
                task.Reads( handle );
            }

            for ( const auto &volume: info.mVolumes ) {
                task.Reads( volume.mField );
            }

            for ( const auto &faces: info.mLocalMaps ) {
                for ( const auto handle: faces ) {
                    task.Reads( handle );
                }
            }

            graph.AddTask( task.Writes( info.mVolumes[index].mLocalLighting )
                .Executes( [this, pipeline, index]( ComputeContext &ctx, Blackboard &b ) {
                    if ( index >= mClouds.size() || mLocalLights.empty() ) {
                        return;
                    }

                    const auto size{ mFrame.mFieldSize / kLocalCacheDivisor };
                    const CloudLightParameters parameters{
                        .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                        .mOutput = ctx.GetUAV( b.Get<CloudsModuleInfo>().mVolumes[index].mLocalLighting ),
                        .mVolume = index,
                    };

                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( ( size.x + kVolumeGroupSide - 1 ) / kVolumeGroupSide, ( size.y + kVolumeGroupSide - 1 ) / kVolumeGroupSide,
                        ( size.z + kVolumeGroupSide - 1 ) / kVolumeGroupSide );
                } ) );
        }
    }

    // Bolts are additive ribbons on the shaded scene, before bloom and tone mapping.
    auto CloudsModule::RegisterBolts( FrameGraph &graph ) -> void {
        const auto blend{ BlendState{}.SetSrcColorFactor( BlendFactor::eOne ).SetDstColorFactor( BlendFactor::eOne ) };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_LightningPipeline" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetAlphaBlendState( blend )
            .AddColorFormat( Format::eRGBA16_FLOAT )
            .PushShader( "CloudsLightning_Vert.slang", FGStageType::eVertex )
            .PushShader( "CloudsLightning_Frag.slang", FGStageType::ePixel ) ) };

        const auto &info{ graph.GetData<CloudsModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        auto task{ FGTask::Raster( "Pass_Clouds_LightningBolts" ) };

        task.Reads( FGPipelineStage::eVertexShader, info.mFrame )
            .Reads( FGPipelineStage::eVertexShader, info.mBolts )
            .Reads( FGPipelineStage::eVertexShader, camera );

        for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mHullPlanes, info.mPaths, info.mDistanceFields } ) {
            task.Reads( handle );
        }

        for ( const auto handle: { info.mDetailNoise, info.mShapeNoise, info.mWeatherMap } ) {
            task.Reads( handle );
        }

        for ( const auto &volume: info.mVolumes ) {
            task.Reads( volume.mField );
        }

        task.Reads( camera )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage );

        graph.AddTask( task.Executes( [this, pipeline]( RasterContext &ctx, Blackboard &b ) {
            if ( mBolts.empty() ) {
                return;
            }

            struct LightningParameters {
                SPointer mFrame{};
                SPointer mCamera{};
                u32 mDepth{};
                u32 mPadding{};
            };

            const LightningParameters parameters{
                .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
            };

            const i32 width{ as<i32>( mFrame.mScreenSize.x ) };
            const i32 height{ as<i32>( mFrame.mScreenSize.y ) };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( Rect{ 0, width, 0, height } )
                .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, Color{}, LoadOp::eLoad ) );
            ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, f32( width ), 0, f32( height ), 0, 1 } ) );
            ctx.Bind( pipeline );
            ctx.SetParameters( parameters );
            ctx.Draw( kBoltVertices, as<u32>( mBolts.size() ) );
            ctx.EndRender();
        } ) );
    }

}// namespace mikoto::renderer
