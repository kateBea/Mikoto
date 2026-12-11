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

#include <cmath>
#include <cstring>

#include <EASTL/sort.h>

#include <Core/String.hh>

#include <Renderer/Clouds/CloudLighting.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainGenerationModule.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;

    static constexpr u32 kCloudSunMapSize{ 1024 };
    static constexpr u32 kCloudLocalMapSize{ 256 };

    auto CloudsModule::SetGeometryManager( GeometryModule &geometry ) -> void {
        mGeometryManagement = &geometry;
    }

    auto CloudsModule::PrepareBolt( const CloudLightningSettings &settings, const CloudLightningState &state ) -> void {
        BuildCloudBolt( settings, state, mBolts );
    }

    // Select up to eight nearby point/spot sources by contribution; internal flashes
    // have priority. Each cloud owns a quarter-field-resolution local-light cache,
    // updated every frame. Finite RGB Beer paths include overlapping clouds, range,
    // cones, HG phase, mesh maps and exact terrain-triangle visibility. A light's Cast
    // shadows controls geometry visibility; cloud attenuation still applies. Receive
    // shadows disables incident-light occlusion consistently for sun and local lights.
    auto CloudsModule::PrepareLocalLighting() -> void {
        struct Candidate {
            CloudLocalLight mLight{};
            f32 mPriority{};
            u64 mGuid{};
        };
        eastl::vector<Candidate> candidates{};
        const auto add{ [&]( CloudLocalLight light, u64 guid, bool flash ) {
            const float3 position{ light.mPositionRange };
            const f32 radius{ light.mPositionRange.w };
            if ( radius <= 0 || light.mColorIntensity.w <= 0 || mRecords.empty() ) {
                return;
            }
            bool intersects{};
            for ( const auto &cloud: mRecords ) {
                const float3 local{ cloud.mWorldToLocal * float4{ position, 1 } };
                // Transform a world sphere conservatively into the cloud's local box.
                const float3 reach{ radius * glm::length( float3{ cloud.mWorldToLocal[0][0], cloud.mWorldToLocal[1][0], cloud.mWorldToLocal[2][0] } ),
                    radius * glm::length( float3{ cloud.mWorldToLocal[0][1], cloud.mWorldToLocal[1][1], cloud.mWorldToLocal[2][1] } ),
                    radius * glm::length( float3{ cloud.mWorldToLocal[0][2], cloud.mWorldToLocal[1][2], cloud.mWorldToLocal[2][2] } ) };
                intersects |= glm::all( glm::lessThanEqual( glm::abs( local ), reach + .5f ) );
            }
            if ( !intersects ) {
                return;
            }
            const float3 delta{ position - float3{ mFrame.mCamera } };
            const f32 brightness{ glm::max( light.mColorIntensity.x, glm::max( light.mColorIntensity.y, light.mColorIntensity.z ) ) * light.mColorIntensity.w };
            candidates.push_back( { light, flash ? 1e30f : brightness / glm::max( glm::dot( delta, delta ), 1.0f ), guid } );
        } };

        for ( u32 i{}; i < mRecords.size(); ++i ) {
            const auto &cloud{ mRecords[i] };
            CloudLocalLight light{};
            light.mPositionRange = cloud.mLightningPositionRadius;
            light.mColorIntensity = cloud.mLightningColorIntensity;
            light.mColorIntensity.w *= light.mPositionRange.w * light.mPositionRange.w * .01f;
            light.mParameters.y = 1;
            light.mControl = { 1, 1, 0, 0 };
            add( light, i, true );
        }

        for ( const auto [entity, tag, transform, component]: mScene->GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }
            const auto type{ component.GetActiveType() };
            if ( type != LightType::ePoint && type != LightType::eSpot ) {
                continue;
            }
            const auto world{ transform.GetWorldTransform() };
            CloudLocalLight light{};
            light.mPositionRange = float4{ float3{ world[3] }, 0 };
            if ( type == LightType::ePoint ) {
                const auto &source{ component.Get<PointLight>() };
                light.mPositionRange.w = source.GetRadius();
                light.mColorIntensity = { source.GetColor(), source.GetIntensity() };
                light.mParameters.y = source.GetSourceRadius();
                light.mControl = { 1, source.IsShadowCaster() ? 1u : 0u, 0, 0 };
            }
            else {
                const auto &source{ component.Get<SpotLight>() };
                light.mPositionRange.w = source.GetRadius();
                light.mDirectionOuter = { source.GetWorldDirection( world ), source.GetOuterCutOff() };
                light.mColorIntensity = { source.GetColor(), source.GetIntensity() };
                light.mParameters = { source.GetCutOff(), .1f, 0, 0 };
                light.mControl = { 2, source.IsShadowCaster() ? 1u : 0u, 0, 0 };
            }
            add( light, tag.GetGuid(), false );
        }
        eastl::sort( candidates.begin(), candidates.end(), []( const auto &a, const auto &b ) {
            return a.mPriority != b.mPriority ? a.mPriority > b.mPriority : a.mGuid < b.mGuid;
        } );
        u64 hash{ 1469598103934665603ull };
        for ( usize i{}; i < glm::min<usize>( candidates.size(), kMaxCloudLocalLights ); ++i ) {
            auto light{ candidates[i].mLight };
            light.mControl.z = mCapacity + as<u32>( i );
            mLocalLights.push_back( light );
            const auto *bytes{ reinterpret_cast<const ubyte *>( &light ) };
            for ( usize j{}; j < sizeof( light ); ++j ) {
                hash = ( hash ^ bytes[j] ) * 1099511628211ull;
            }
        }
        if ( hash != mLocalLightHash || !mBolts.empty() ) {
            mFrame.mControl.z = 0;
        }
        mLocalLightHash = hash;
        mFrame.mLightingControl = { as<u32>( mLocalLights.size() ), as<u32>( mBolts.size() ), as<u32>( mRecords.size() ), 0 };
    }

    auto CloudsModule::PrepareInteractions() -> void {
        eastl::vector<entt::entity> entities{};
        const auto &registry{ mScene->GetRegistry() };
        for ( const auto [entity, tag, transform, interaction]: registry.view<scene::TagComponent, scene::TransformComponent, scene::CloudInteractionComponent>().each() ) {
            if ( tag.IsActive() && interaction.IsEnabled() && interaction.GetStrength() > 0 ) {
                entities.push_back( entity );
            }
        }
        eastl::sort( entities.begin(), entities.end(), [&]( auto a, auto b ) {
            return registry.get<scene::TagComponent>( a ).GetGuid() < registry.get<scene::TagComponent>( b ).GetGuid();
        } );
        u64 hash{ 1469598103934665603ull };
        for ( const auto entity: entities ) {
            if ( mInteractions.size() == 64 ) {
                break;
            }
            const auto &interaction{ registry.get<scene::CloudInteractionComponent>( entity ) };
            const auto world{ registry.get<scene::TransformComponent>( entity ).GetWorldTransform() * glm::scale( float4x4{ 1 }, interaction.GetDimensions() ) };
            if ( glm::abs( glm::determinant( world ) ) < 1e-12f ) {
                continue;
            }
            const float3 center{ world[3] };
            const float3 extent{ ( glm::abs( float3{ world[0] } ) + glm::abs( float3{ world[1] } ) + glm::abs( float3{ world[2] } ) ) * .5f };
            if ( glm::any( glm::lessThan( center + extent, float3{ mFrame.mBoundsMin } ) ) ||
                 glm::any( glm::greaterThan( center - extent, float3{ mFrame.mBoundsMax } ) ) ) {
                continue;
            }
            CloudInteractionRecord record{ glm::inverse( world ), { as<u32>( interaction.GetShape() ), interaction.GetStrength(), interaction.GetFeather(), 0 } };
            mInteractions.push_back( record );
            const auto *bytes{ reinterpret_cast<const ubyte *>( &record ) };
            for ( usize i{}; i < sizeof( record ); ++i ) {
                hash = ( hash ^ bytes[i] ) * 1099511628211ull;
            }
        }
        if ( hash != mInteractionHash ) {
            mFrame.mControl.z = 0;
            mResetLighting = true;
            mFrame.mFiltering.y = 1;
        }
        mInteractionHash = hash;
        mFrame.mLightingControl.w = as<u32>( mInteractions.size() );
    }

    // Frames a mesh-shadow map is reused before it is redrawn, for moving casters.
    static constexpr core::u32 kCloudMeshShadowRefreshFrames{ 8 };

    auto CloudsModule::RegisterMeshLighting( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<CloudsModuleInfo>() };

        // New graph textures hold no depth yet.
        mShadowCache.assign( ( mCapacity + kMaxCloudLocalLights ) * 6, ShadowCacheEntry{} );
        const auto buffer{ [&]( cstr name, usize size, bool indirect = false ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( size )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest |
                               ( indirect ? BufferUsageFlagsBits::IndirectDraw : BufferUsageFlagsBits::Structured ) ) );
        } };
        info.mLocalLights = buffer( "Clouds_LocalLights", kMaxCloudLocalLights * sizeof( CloudLocalLight ) );
        info.mMeshShadows = buffer( "Clouds_MeshShadows", ( mCapacity + kMaxCloudLocalLights ) * sizeof( CloudMeshShadow ) );
        info.mBolts = buffer( "Clouds_Bolts", kMaxCloudBoltSegments * sizeof( CloudBoltSegment ) );
        const auto map{ [&]( const eastl::string &name, u32 size ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( size )
                .SetHeight( size )
                .SetFormat( Format::eD32 )
                .SetUsage( TextureUsageFlagsBits::DepthTarget | TextureUsageFlagsBits::ShaderResource ) );
        } };
        for ( u32 i{}; i < mCapacity; ++i ) {
            info.mSunMaps[i] = map( string::Format( "Clouds_SunMesh_{}", i ), kCloudSunMapSize );
        }
        for ( u32 i{}; i < kMaxCloudLocalLights; ++i ) {
            for ( u32 face{}; face < 6; ++face ) {
                info.mLocalMaps[i][face] = map( string::Format( "Clouds_LocalMesh_{}_{}", i, face ), kCloudLocalMapSize );
            }
        }
        {
            const auto &info{ graph.GetData<CloudsModuleInfo>() };

            auto task{ FGTask::Transfer( "Pass_Clouds_LightUpload" ) };

            for ( const auto handle: { info.mFrame, info.mLocalLights, info.mMeshShadows, info.mBolts } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                UploadMeshLighting( ctx, b );
            } ) );
        }

        // Every redrawn map is a view of one GPU caster cull; UploadMeshLighting picks the views.
        mCasters.Register( graph, "Clouds_Casters", mCapacity + kMaxCloudLocalLights * 6, GeometryDrawSet::eLight,
            graph.GetData<CloudsModuleInfo>().mMeshShadows );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            views.assign( mCasterViews.begin(), mCasterViews.end() );
        } );

        // Sun maps store projected z, so they need no SV_Depth export and keep early depth.
        const auto pipelines{ CreateShadowCasterPipelines( graph, "Clouds_MeshShadow" ) };
        {
            const auto &info{ graph.GetData<CloudsModuleInfo>() };
            const auto &scene{ graph.GetData<GeometrySceneInfo>() };

            auto task{ FGTask::Raster( "Pass_Clouds_MeshShadows" ) };

            for ( u32 i{}; i < mCapacity; ++i ) {
                task.DepthAttachment( info.mSunMaps[i] );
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
                if ( !mGeometryManagement ) {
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
                    // Unchanged maps keep last frame's depth.
                    if ( !view.mRender ) {
                        continue;
                    }

                    parameters.mRecord = view.mRecord;
                    parameters.mFace = view.mFace;
                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( Rect{ 0, as<i32>( view.mSize ), 0, as<i32>( view.mSize ) } )
                        .AddDepthTarget( view.mTarget, LoadOp::eClear ) );
                    ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, float( view.mSize ), 0, float( view.mSize ), 0, 1 } ) );

                    // Records below mCapacity are sun maps; local lights export radial depth.
                    ( void )DrawShadowCasters( ctx, scene, mCasters, view.mView, pipelines, view.mRecord < mCapacity, parameters );
                    ctx.EndRender();
                }
            } ) );
        }
        RegisterLocalLighting( graph );
    }

    auto CloudsModule::UploadMeshLighting( TransferContext &ctx, Blackboard &b ) -> void {
        const auto &info{ b.Get<CloudsModuleInfo>() };
        mMeshShadows.assign( mCapacity + kMaxCloudLocalLights, CloudMeshShadow{} );
        mShadowViews.clear();
        mCasterViews.clear();
        const auto casterRevision{ mGeometryManagement ? mGeometryManagement->GetContentRevision() : core::u64{} };
        const auto add{ [&]( u32 record, u32 face, FGTextureHandle target, u32 size ) {
            auto &shadow{ mMeshShadows[record] };
            shadow.mTextureIDs[face] = ctx.GetSRV( target );
            ShadowView view{ target, record, face, size };

            // Skip redrawing a map whose light and casters are unchanged.
            auto &cache{ mShadowCache[record * 6 + face] };
            const bool reusable{ cache.mValid && cache.mViewProjection == shadow.mViewProjection[face] &&
                                 cache.mCasterRevision == casterRevision && cache.mAge < kCloudMeshShadowRefreshFrames };

            if ( reusable ) {
                ++cache.mAge;
                view.mRender = false;
            }
            else if ( !mGeometryManagement ) {
                // Nothing is drawn without geometry, so nothing is cached either.
                cache = ShadowCacheEntry{};
            }
            else {
                cache = ShadowCacheEntry{
                    .mViewProjection = shadow.mViewProjection[face],
                    .mCasterRevision = casterRevision,
                    .mAge = 0,
                    .mValid = true,
                };
            }

            // Redrawn maps cull their casters on the GPU, as views of one batch.
            if ( view.mRender && mGeometryManagement ) {
                view.mView = as<u32>( mCasterViews.size() );
                mCasterViews.push_back( MakeGeometryCullView( shadow.mViewProjection[face] ) );
            }
            mShadowViews.push_back( view );
        } };
        for ( u32 i{}; i < mRecords.size(); ++i ) {
            auto &shadow{ mMeshShadows[i] };
            if ( ( mRecords[i].mFlags.w & 2u ) == 0 ) {
                continue;
            }
            shadow.mFaceCount = 1;
            shadow.mLightType = 0;
            shadow.mViewProjection[0] = BuildCloudSunShadow( mRecords[i].mLocalToWorld, float3{ mFrame.mSunDirection }, kCloudSunMapSize, mSettings.mMaxDistance );
            const auto &matrix{ shadow.mViewProjection[0] };
            const float depthScale{ glm::length( float3{ matrix[0].z, matrix[1].z, matrix[2].z } ) };
            shadow.mBias.x = .05f * depthScale;
            add( i, 0, info.mSunMaps[i], kCloudSunMapSize );
        }
        for ( u32 i{}; i < mLocalLights.size(); ++i ) {
            const auto &light{ mLocalLights[i] };
            if ( !light.mControl.y ) {
                continue;
            }
            const u32 index{ mCapacity + i };
            auto &shadow{ mMeshShadows[index] };
            shadow.mLightType = as<i32>( light.mControl.x );
            shadow.mPositionRange = light.mPositionRange;
            shadow.mFaceCount = light.mControl.x == 1 ? 6 : 1;
            shadow.mBias.x = .01f / light.mPositionRange.w;
            for ( u32 face{}; face < shadow.mFaceCount; ++face ) {
                shadow.mViewProjection[face] = BuildCloudLocalShadow( float3{ light.mPositionRange }, float3{ light.mDirectionOuter },
                    light.mPositionRange.w, light.mDirectionOuter.w, face, light.mControl.x == 1 );
                add( index, face, info.mLocalMaps[i][face], kCloudLocalMapSize );
            }
        }
        if ( mGeometryManagement ) {
            const auto revision{ mGeometryManagement->GetContentRevision() };
            if ( revision != mCasterRevision ) {
                mFrame.mControl.z = 0;
            }
            mCasterRevision = revision;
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

    auto CloudsModule::RegisterLocalLighting( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_LocalLightingPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsLocalLighting_Comp.slang", FGStageType::eCompute ) ) };
        for ( u32 i{}; i < mCapacity; ++i ) {
            const auto output{ graph.GetData<CloudsModuleInfo>().mVolumes[i].mLocalLighting };
            {
                const auto &info{ graph.GetData<CloudsModuleInfo>() };
                const auto &terrain{ graph.GetData<TerrainGenerationInfo>() };

                auto task{ FGTask::Compute( string::Format( "Pass_Clouds_LocalLighting_{}", i ) ) };

                for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mLocalLights, info.mMeshShadows, info.mDistanceFields,
                          terrain.mVertices, terrain.mSamplingRecords, terrain.mHeightBounds } ) {
                    task.Reads( handle );
                }

                for ( const auto &volume: info.mVolumes ) {
                    task.Reads( volume.mModel );
                }

                task.Reads( info.mNoise );

                for ( const auto &faces: info.mLocalMaps ) {
                    for ( const auto handle: faces ) {
                        task.Reads( handle );
                    }
                }

                task.Writes( output );

                graph.AddTask( task.Executes( [this, pipeline, output, i]( ComputeContext &ctx, Blackboard &b ) {
                    if ( i >= mRecords.size() || mLocalLights.empty() ) {
                        return;
                    }
                    struct Parameters {
                        SPointer mFrame{};
                        SPointer mModels{};
                        SPointer mCamera{};
                        u32 mOutput{};
                        u32 mMetadata{};
                        u32 mInput{};
                        u32 mInputMetadata{};
                        u32 mHistory{};
                        u32 mHistoryMetadata{};
                        u32 mDepth{};
                        u32 mVolume{};
                    } parameters{};
                    parameters.mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame );
                    parameters.mOutput = ctx.GetUAV( output );
                    parameters.mVolume = i;
                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( ( mFrame.mResolution.x / 4 + 3 ) / 4, ( mFrame.mResolution.y / 4 + 3 ) / 4, ( mFrame.mResolution.z / 4 + 3 ) / 4 );
                } ) );
            }
        }
    }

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
        {
            const auto &info{ graph.GetData<CloudsModuleInfo>() };

            auto task{ FGTask::Raster( "Pass_Clouds_LightningBolts" ) };

            task.Reads( FGPipelineStage::eVertexShader, info.mFrame )
                .Reads( FGPipelineStage::eVertexShader, info.mBolts )
                .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData );

            for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mDistanceFields } ) {
                task.Reads( handle );
            }

            for ( const auto &volume: info.mVolumes ) {
                task.Reads( volume.mModel );
            }

            task.Reads( info.mNoise )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage );

            graph.AddTask( task.Executes( [this, pipeline]( RasterContext &ctx, Blackboard &b ) {
                if ( mBolts.empty() ) {
                    return;
                }
                struct Parameters {
                    SPointer mFrame{};
                    SPointer mCamera{};
                    u32 mDepth{};
                    u32 mPadding{};
                } parameters{
                    .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                };
                const i32 width{ as<i32>( mFrame.mScreen.x ) };
                const i32 height{ as<i32>( mFrame.mScreen.y ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ 0, width, 0, height } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, Color{}, LoadOp::eLoad ) );
                ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, float( width ), 0, float( height ), 0, 1 } ) );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Draw( 6, as<u32>( mBolts.size() ) );
                ctx.EndRender();
            } ) );
        }
    }

}// namespace mikoto::renderer
