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

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <glm/gtx/compatibility.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>

namespace mikoto::renderer {

    // https://gamedev.net/tutorials/programming/graphics/contact-hardening-soft-shadows-made-fast-r4906#section-1

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer::rhi;

    ShadowMappingModule::ShadowMappingModule( ShadowMapQuality quality ) {
        SetShadowMapsQuality( quality );
    }

    auto CreateShadowCasterPipelines( FrameGraph &graph, const char *prefix ) -> ShadowCasterPipelines {
        const auto base{ FGPipelineDescription{}
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .SetDepthFormat( rhi::Format::eD32 ) };

        const auto create{ [&]( const char *name, const char *vertex, const char *pixel ) {
            auto description{ base };
            description.SetName( string::Format( "{}_{}", prefix, name ) )
                .PushShader( vertex, FGStageType::eVertex )
                .PushShader( pixel, FGStageType::ePixel );
            return graph.Create( description );
        } };

        // Static and cached casters read positions only; general casters pull full vertices
        // for coverage ( alpha, sidedness ), skinning and foliage. Casters stay on the vertex
        // path even when the camera uses mesh shaders: hardware vertex reuse and shadow LODs
        // beat expanding full material meshlets for every map.
        ShadowCasterPipelines pipelines{};
        pipelines.mLocal = {
            create( "StaticOpaque", "ShadowOpaqueStatic_Vert.slang", "ShadowOpaque_Frag.slang" ),
            create( "CachedOpaque", "ShadowOpaqueCached_Vert.slang", "ShadowOpaque_Frag.slang" ),
            create( "Coverage", "DirLightShadows_Vert.slang", "DirLightShadows_Frag.slang" ),
        };
        pipelines.mDirectional = {
            create( "DirectionalStatic", "ShadowOpaqueDirectional_Vert.slang", "ShadowOpaqueDirectional_Frag.slang" ),
            create( "DirectionalCached", "ShadowOpaqueDirectionalCached_Vert.slang", "ShadowOpaqueDirectional_Frag.slang" ),
            create( "DirectionalCoverage", "DirLightShadows_Vert.slang", "DirLightShadowsDirectional_Frag.slang" ),
        };

        return pipelines;
    }

    auto DrawShadowCasters( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewBatch &casters,
        core::u32 view, const ShadowCasterPipelines &pipelines, bool directional, ShadowDrawParameters &parameters ) -> core::u32 {
        if ( !scene.mLightDraws ) {
            return 0;
        }

        parameters.mScene = context.GetAddress( scene.mSceneBuffer );
        parameters.mInstances = casters.GetInstanceList( context, view );

        // Position-only paths read positions straight from their store; the draw's vertexOffset
        // selects the mesh ( arena, 12-byte float3 ) or the instance ( deformation cache, float4 ).
        const auto arenaPositions{ context.GetAddress( scene.mAttributeBuffer ) };
        const auto cachedPositions{ context.GetAddress( scene.mDeformationBuffer ) };
        const auto &table{ *scene.mLightDraws };
        const auto &paths{ directional ? pipelines.mDirectional : pipelines.mLocal };
        core::u32 submitted{};

        for ( core::u32 path{}; path < kGeometryLightPathCount; ++path ) {
            const auto draws{ table.mFirstDraw[path + 1] - table.mFirstDraw[path] };

            if ( draws == 0 ) {
                continue;
            }

            parameters.mPositions = path == core::as<core::u32>( GeometryLightPath::eCached ) ? cachedPositions : arenaPositions;

            context.Bind( paths[path] );
            context.SetParameters( parameters );
            casters.Draw( context, scene, view, static_cast<GeometryLightPath>( path ) );
            submitted += draws;
        }

        return submitted;
    }

    auto HasShadowLight( const scene::World *world, const LightType type, const core::u32 slot ) -> bool {
        const auto index{ core::as<core::usize>( type ) };

        if ( !world ) {
            return false;
        }

        const auto &counts{ world->GetRenderState()->GetLights().mShadowLights };
        return index < counts.size() && slot < counts[index];
    }

    auto ShadowMappingModule::SetScene( const scene::World* scene ) -> void {
        MKT_BEGIN_PROFILER();
        mScene = scene;
    }

    auto ShadowMappingModule::SetCamera( const scene::Camera* camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto ShadowMappingModule::SetShadowMapsQuality( ShadowMapQuality quality ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mRegistered ) {
            MKT_CORE_LOGGER_WARN( "Shadow quality must be set before registering the frame graph." );
            return;
        }

        core::u32 dimensions{ 1024 };

        switch ( quality ) {
            case ShadowMapQuality::eLow:
                dimensions = 512;
                break;
            case ShadowMapQuality::eMedium:
                dimensions = 1024;
                break;
            case ShadowMapQuality::eHigh:
                dimensions = 4096;
                break;
            default:
                break;
        }

        mDirectionalSize = mSpotSize = dimensions;
        mPointSize = glm::max( 256u, mDirectionalSize / 2 );
    }

    auto ShadowMappingModule::SetCascadedShadowsEnabled( bool enabled ) -> void {
        if ( mRegistered ) {
            MKT_CORE_LOGGER_WARN( "Cascade mode must be set before registering the frame graph." );
            return;
        }

        mDirectionalCascadeCount = enabled ? kDirectionalCascades : 1u;
    }

    auto ShadowMappingModule::SetCascadeRotationEnabled( bool enabled ) -> void {
        mCascadeRotationEnabled = enabled;

        // Disabling must not leave a reused cascade one frame behind.
        for ( auto& cache: mCascadeCache ) {
            cache.mIsValid = false;
        }
    }

    auto ShadowMappingModule::GetDiagnostics() const -> const ShadowDiagnostics& {
        MKT_BEGIN_PROFILER();
        return mDiagnostics;
    }

    auto ShadowMappingModule::SetShadowMappDistance( core::f32 distance ) -> void {
        mCascadesDistance = math::Clamp( distance, 200.0f, 1000.0f );
    }

    auto ShadowMappingModule::SetShadowLodMaxError( core::f32 texels ) -> void {
        mShadowLodMaxError = glm::max( texels, 0.0f );
    }

    auto ShadowMappingModule::GetShadowLodMaxError() const -> core::f32 {
        return mShadowLodMaxError;
    }

    auto ShadowMappingModule::HasShadows() const -> bool {
        return HasShadowLight( mScene, LightType::eDirectional ) || HasShadowLight( mScene, LightType::ePoint ) || HasShadowLight( mScene, LightType::eSpot );
    }

    auto ShadowMappingModule::RegisterUploadPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();
        auto& info = graph.GetOrCreate<ShadowMapInfo>();
        mRegistered = true;

        info.mRecordsBuffer = graph.Create( FGBufferDescription{}
            .SetName( "ShadowRecords" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetElementsSize( kMaxShadowRecords, sizeof( ShadowMapParameters ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );

        graph.AddTask( FGTask::Transfer( "ShadowMaps_Upload" )
            // Orders the CPU light snapshot before the shadow records and caster views.
            .CopySource( graph.GetData<PrepassModuleInfo>().mLightsBuffer )
            .CopyDestination( info.mRecordsBuffer )
            .Executes( [this]( TransferContext& ctx, core::Blackboard& b ) {
                UploadShadowMaps( ctx, b );
            } ) );
    }

    auto ShadowMappingModule::RegisterShadowMaps( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto& info = graph.GetOrCreate<ShadowMapInfo>();
        
        info.mDirectionalSize = mDirectionalSize;
        info.mDirectionalCascadeCount = mDirectionalCascadeCount;
        
        const auto create = [&]( core::cstr kind, core::u32 light, core::u32 face, core::u32 size ) {
            const auto texture = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "{}Shadow_{}_{}", kind, light, face ) )
                .SetWidth( size )
                .SetHeight( size )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
                .SetFormat( renderer::rhi::Format::eD32 ) );
            info.mMaps.push_back( texture );
            return texture;
        };

        // TODO: grow on demand
        // Construct maps for each type
        for ( core::u32 light = 0; light < kMaxShadowLightsPerType; ++light ) {
            for ( core::u32 face = 0; face < mDirectionalCascadeCount; ++face ) {
                info.mDirectional[light][face] = create( "Directional", light, face, mDirectionalSize );
            }

            for ( core::u32 face = 0; face < 6; ++face ) {
                info.mPoint[light][face] = create( "Point", light, face, mPointSize );
            }

            info.mSpot[light] = create( "Spot", light, 0, mSpotSize );
        }

        info.mPipelines = CreateShadowCasterPipelines( graph, "ShadowMapping" );

        // One GPU cull for every map: each map is a view of the light draw table.
        mCasters.SetCondition( [this] { return HasShadows(); } );
        mCasters.Register( graph, "ShadowCasters", core::as<core::u32>( kMaxShadowViews ), GeometryDrawSet::eLight, info.mRecordsBuffer );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            BuildCasterViews( views );
        } );
        info.mViews = &mCasters;

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto render{ FGTask::Raster( "ShadowMaps_Render" ) };

        for ( const auto texture: info.mMaps ) {
            render.DepthAttachment( texture );
        }

        UseGeometryScene( render, scene, FGPipelineStage::eVertexShader );
        mCasters.Use( render, FGPipelineStage::eVertexShader );

        render.Reads( FGPipelineStage::eVertexShader, info.mRecordsBuffer )
            .IndexBuffer( scene.mIndexBuffer )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer );

        graph.AddTask( render.RunsWhen( [this] { return HasShadows(); } )
            .Executes( [this]( RasterContext& ctx, core::Blackboard& b ) {
            RenderShadowMaps( ctx, b );
        } ) );
    }

    auto ShadowMappingModule::RegisterDirectionalVisibility( FrameGraph& graph, rhi::RenderResolution resolution ) -> void {
        // Tardif's screen-space soft-shadow chain, adapted to compute passes and one
        // visibility image per directional light so shadowing never darkens IBL or other lights.
        // https://alextardif.com/shadowmapping.html
        const auto dimensions{ InferDimensions( resolution ) };
        const core::u32 imageWidth{ as<core::u32>( dimensions.first ) };
        const core::u32 imageHeight{ as<core::u32>( dimensions.second ) };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ShadowMaps_VisibilityPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "ShadowVisibility_Comp.slang", FGStageType::eCompute ) ) };

        enum class VisibilityStage : core::u32 {
            eEvaluate,
            eDownsample,
            eBlurHorizontal,
            eBlurVertical,
            eUpsample
        };

        struct VisibilityParameters {
            core::u64 mCamera{};
            core::u32 mRecords{};
            core::u32 mRecord{};
            core::u32 mDepth{};
            core::u32 mInput{ ~core::u32{} };
            core::u32 mOutput{};
            core::u32 mStage{};
            core::float3 mToLight{};
            core::u32 mRawVisibility{ ~core::u32{} };
        };

        const eastl::array<core::cstr, 5> stageNames{
            "Visibility", "Downsample", "BlurHorizontal", "BlurVertical", "Upsample"
        };
        auto& shadows{ graph.GetOrCreate<ShadowMapInfo>() };

        // Keep a sampled receiver-depth snapshot separate from the later read-only
        // depth attachment. Material passes can then sample it without changing that attachment's layout.
        const auto receiverPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ShadowMaps_ReceiverDataPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "ShadowReceiverDepth_Comp.slang", FGStageType::eCompute ) ) };
        shadows.mVisibilityDepth = graph.Create( FGTextureDescription{}
            .SetName( "ShadowMaps_ReceiverDepth" )
            .SetWidth( imageWidth )
            .SetHeight( imageHeight )
            .SetFormat( rhi::Format::eRGBA32_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );

        graph.AddTask( FGTask::Compute( "ShadowMaps_ReceiverDepth" )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Writes( graph.GetData<ShadowMapInfo>().mVisibilityDepth )
            .Reads( graph.GetData<ShadowMapInfo>().mRecordsBuffer )
            .RunsWhen( [this] { return HasShadowLight( mScene, LightType::eDirectional ); } )
            .Executes( [receiverPipeline, imageWidth, imageHeight]( ComputeContext &ctx, core::Blackboard &b ) {
                const auto& data{ b.Get<ShadowMapInfo>() };

                if ( eastl::all_of( data.mDirectionalRecords.begin(), data.mDirectionalRecords.end(),
                         []( core::u32 record ) {
                             return record == ~core::u32{};
                         } ) ) {
                    return;
                }

                struct Parameters {
                    core::u32 mDepth{};
                    core::u32 mOutput{};
                } parameters{
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = ctx.GetUAV( data.mVisibilityDepth ),
                };
                ctx.Bind( receiverPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( imageWidth + 7 ) / 8, ( imageHeight + 7 ) / 8, 1 );
            } ) );

        for ( core::u32 light{}; light < kMaxShadowLightsPerType; ++light ) {
            eastl::array<FGTextureHandle, 5> images{};

            for ( core::u32 index{}; index < images.size(); ++index ) {
                const bool fullResolution{ index == 0 || index == 4 };
                const core::u32 width{ fullResolution ? imageWidth : ( imageWidth + 1 ) / 2 };
                const core::u32 height{ fullResolution ? imageHeight : ( imageHeight + 1 ) / 2 };
                images[index] = graph.Create( FGTextureDescription{}
                    .SetName( string::Format( "ShadowMaps_{}_{}", stageNames[index], light ) )
                    .SetWidth( width )
                    .SetHeight( height )
                    .SetFormat( rhi::Format::eR16_FLOAT )
                    .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
            }

            shadows.mDirectionalVisibility[light] = images.back();

            for ( core::u32 index{}; index < images.size(); ++index ) {
                const auto stage{ static_cast<VisibilityStage>( index ) };
                const auto output{ images[index] };
                const auto input{ index ? images[index - 1] : FGTextureHandle{} };
                const auto raw{ images.front() };
                const bool fullResolution{ index == 0 || index == 4 };
                const core::u32 width{ fullResolution ? imageWidth : ( imageWidth + 1 ) / 2 };
                const core::u32 height{ fullResolution ? imageHeight : ( imageHeight + 1 ) / 2 };

                {
                    const auto& data{ graph.GetData<ShadowMapInfo>() };

                    auto task{ FGTask::Compute( string::Format( "ShadowMaps_{}_{}", stageNames[index], light ) ) };

                    task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                        .Reads( data.mVisibilityDepth )
                        .Writes( output );

                    if ( stage == VisibilityStage::eEvaluate ) {
                        task.Reads( data.mRecordsBuffer );

                        // Hair's opacity shadow maps darken the sun's visibility ( HairModule ).
                        if ( const auto *hair{ graph.TryGetData<HairOpacityInfo>() } ) {
                            hair->DeclareReads( task );
                        }

                        for ( const auto map: data.mDirectional[light] ) {
                            if ( map.mHandle ) {
                                task.Reads( map );
                            }
                        }
                    }
                    else {
                        task.Reads( input );

                        if ( stage == VisibilityStage::eUpsample ) {
                            task.Reads( raw );
                        }
                    }

                    graph.AddTask( task.RunsWhen( [this, light] { return mSoftShadowsEnabled && HasShadowLight( mScene, LightType::eDirectional, light ); } )
                        .Executes( [this, stage, light, input, raw, output, pipeline, width, height]( ComputeContext& ctx, core::Blackboard& b ) {
                        const auto& data{ b.Get<ShadowMapInfo>() };

                        if ( data.mDirectionalRecords[light] == ~core::u32{} ) {
                            return;
                        }

                        VisibilityParameters parameters{
                            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                            .mRecords = ctx.GetSRV( data.mRecordsBuffer ),
                            .mRecord = data.mDirectionalRecords[light],
                            .mDepth = ctx.GetSRV( data.mVisibilityDepth ),
                            .mOutput = ctx.GetUAV( output ),
                            .mStage = as<core::u32>( stage ),
                            .mToLight = data.mDirectionalToLight[light]
                        };

                        if ( input.mHandle ) {
                            parameters.mInput = ctx.GetSRV( input );
                        }

                        if ( stage == VisibilityStage::eUpsample ) {
                            parameters.mRawVisibility = ctx.GetSRV( raw );
                        }

                        ctx.Bind( pipeline );
                        ctx.SetParameters( parameters );
                        ctx.Dispatch( ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
                    } ) );
                }
            }
        }
    }

    auto ShadowMappingModule::UploadShadowMaps( TransferContext& ctx, core::Blackboard& b ) -> void {
        MKT_BEGIN_PROFILER();

        auto& shadows = b.Get<ShadowMapInfo>();
        const auto& lights{ b.Get<PrepassModuleInfo>() };

        mViews.clear();
        shadows.mRecordCount = 0;
        shadows.mDirectionalRecords.fill( ~core::u32{} );
        shadows.mDirectionalRefreshMasks.fill( 0 );
        mDiagnostics = {};
        ++mFrameIndex;

        if ( !mScene || !lights.mCpuLights ) {
            return;
        }

        mRecords = {};
        auto& records{ mRecords };
        shadows.mRecordCount = glm::min( lights.mShadowRecordCount, kMaxShadowRecords );
        const auto add = [&]( core::u32 record, core::u32 face, FGTextureHandle texture, core::u32 size ) {
            records[record].mTextureIDs[face] = ctx.GetSRV( texture );
            mViews.push_back( { texture, record, face, size } );
        };

        for ( core::u32 index = 0; index < lights.mActiveLightCount; ++index ) {
            const auto& light = lights.mCpuLights[index];

            if ( light.mActiveLightType >= 0 && light.mActiveLightType < 3 ) {
                ++mDiagnostics.mActiveLights[light.mActiveLightType];
            }

            if ( light.mShadowIndex < 0 || core::as<core::u32>( light.mShadowIndex ) >= shadows.mRecordCount || light.mShadowSlot >= kMaxShadowLightsPerType ) {
                continue;
            }

            const core::u32 id{ core::as<core::u32>( light.mShadowIndex ) };
            const core::u32 slot{ light.mShadowSlot };
            auto& record = records[id];
            record.mLightType = light.mActiveLightType;
            record.mPositionRange = { core::float3( light.mPosition ), light.mRadius };
            record.mBias = { .00003f, .00015f, 0, 0 };

            if ( light.mActiveLightType == core::as<core::i32>( LightType::eDirectional ) ) {
                if ( !mCamera ) {
                    continue;
                }

                const auto cascades = BuildDirectionalCascades( glm::inverse( mCamera->GetProjection() ), glm::inverse( mCamera->GetViewMatrix() ),
                    mCamera->GetNearPlane(), mCamera->GetFarPlane(), core::float3( light.mDirection ),
                    mDirectionalSize, mCascadesDistance );
                record.mCascadeSplits = cascades.splits;
                record.mPositionRange.w = mCamera->GetNearPlane();
                record.mFaceCount = mDirectionalCascadeCount;

                // Directional bias is in meters. Convert separately for each
                // cascade in the shader so padded light depth ranges cannot
                // turn a small precision offset into detached car-sized gaps.
                record.mBias = { .002f, .008f, 0, 0 };
                shadows.mDirectionalRecords[slot] = id;
                shadows.mDirectionalToLight[slot] = -core::float3{ light.mDirection };

                // Cascades occupy slots 0..3. The remaining directional-only slots
                // publish the filtered visibility and its receiver depth without enlarging draw constants.
                const auto visibility{ shadows.mDirectionalVisibility[slot] };
                record.mTextureIDs[4] = mSoftShadowsEnabled && visibility.mHandle ? ctx.GetSRV( visibility ) : ~core::u32{};
                const auto receivers{ shadows.mGrassReceiverData[slot] };
                record.mTextureIDs[5] = receivers.mHandle    ? ctx.GetSRV( receivers )
                                        : visibility.mHandle ? ctx.GetSRV( shadows.mVisibilityDepth )
                                                             : ~core::u32{};

                // A reused cascade keeps the projection its map was drawn with.
                // Any change to the light or the cascade fit redraws all of them.
                auto& cache{ mCascadeCache[slot] };
                const core::float3 direction{ light.mDirection };
                const bool canReuse{ mCascadeRotationEnabled &&
                    cache.mIsValid &&
                    cache.mRecord == id &&
                    cache.mDistance == mCascadesDistance &&
                    glm::all( glm::equal( cache.mDirection, direction ) ) };

                for ( core::u32 face = 0; face < mDirectionalCascadeCount; ++face ) {
                    const bool rotated{ face >= kAlwaysRefreshedCascades };
                    const bool refresh{ !canReuse || !rotated || ( mFrameIndex % 2 ) == ( face % 2 ) };

                    if ( refresh ) {
                        cache.mMatrices[face] = cascades.matrices[face];
                        record.mViewProjection[face] = cascades.matrices[face];
                        shadows.mDirectionalRefreshMasks[slot] |= 1u << face;
                        add( id, face, shadows.mDirectional[slot][face], mDirectionalSize );
                    }
                    else {
                        // Sample last frame's map with last frame's projection.
                        record.mViewProjection[face] = cache.mMatrices[face];
                        record.mTextureIDs[face] = ctx.GetSRV( shadows.mDirectional[slot][face] );
                        ++mDiagnostics.mReusedCascades;
                    }
                }

                cache.mDirection = direction;
                cache.mDistance = mCascadesDistance;
                cache.mRecord = id;
                cache.mIsValid = true;
            }
            else if ( light.mActiveLightType == core::as<core::i32>( LightType::ePoint ) ) {
                const auto matrices = PointShadowMatrices( float3( light.mPosition ), light.mRadius );
                record.mFaceCount = 6;

                for ( core::u32 face = 0; face < 6; ++face ) {
                    record.mViewProjection[face] = matrices[face];
                    add( id, face, shadows.mPoint[slot][face], mPointSize );
                }
            }
            else if ( light.mActiveLightType == core::as<core::i32>( LightType::eSpot ) ) {
                record.mFaceCount = 1;
                record.mViewProjection[0] = SpotShadowMatrix( core::float3( light.mPosition ), core::float3( light.mDirection ), light.mOuterCutOff, light.mRadius );
                add( id, 0, shadows.mSpot[slot], mSpotSize );
            }

            // z: source radius (local) or tan(solar half-angle); w: PCSS enable.
            record.mBias.z = light.mPadding;
            record.mBias.w = mSoftShadowsEnabled ? 1.0f : 0.0f;
            if ( record.mFaceCount ) {
                ++mDiagnostics.mMappedLights[light.mActiveLightType];
            }
        }

        if ( shadows.mRecordCount ) {
            ctx.Upload( shadows.mRecordsBuffer, 0, records.data(), shadows.mRecordCount * sizeof( ShadowMapParameters ) );
        }
    }

    auto ShadowMappingModule::BuildCasterViews( eastl::vector<GeometryCullView> &views ) const -> void {
        // Each light's actual clip volume, including the upstream depth padding of
        // directional cascades. Camera visibility is not a caster test.
        for ( const auto &view: mViews ) {
            auto cull{ MakeGeometryCullView( mRecords[view.mRecord].mViewProjection[view.mFace], kGeometryCullShadowLodBit ) };
            cull.mShadowResolution = view.mSize;
            cull.mShadowError = mShadowLodMaxError;
            views.push_back( cull );
        }
    }

    auto ShadowMappingModule::RenderShadowMaps( RasterContext& ctx, core::Blackboard& b ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mViews.empty() ) {
            return;
        }

        const auto& shadows = b.Get<ShadowMapInfo>();
        const auto& scene = b.Get<GeometrySceneInfo>();

        ShadowDrawParameters params{
            .mRecords = ctx.GetAddress( shadows.mRecordsBuffer ),
            .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
            .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
        };

        mDiagnostics.mCasterBatches = scene.mLightDraws ? core::as<core::u32>( scene.mLightDraws->mDraws.size() ) : 0u;

        for ( core::u32 index{}; index < mViews.size(); ++index ) {
            const auto &view{ mViews[index] };
            params.mRecord = view.mRecord;
            params.mFace = view.mFace;

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( renderer::rhi::Rect{ 0, core::as<core::i32>( view.mSize ), 0, core::as<core::i32>( view.mSize ) } )
                .AddDepthTarget( view.mTarget, renderer::rhi::LoadOp::eClear ) );

            ctx.SetViewport( renderer::rhi::ViewportState{}
                .AddViewportAndScissorRect( Viewport( 0, core::as<core::f32>( view.mSize ), 0, core::as<core::f32>( view.mSize ), 0, 1 ) ) );

            // Directional maps store the rasterizer's projected depth; local lights export radial depth.
            const bool directional{ mRecords[view.mRecord].mLightType == core::as<core::i32>( LightType::eDirectional ) };
            mDiagnostics.mSubmittedBatches += DrawShadowCasters( ctx, scene, mCasters, index, shadows.mPipelines, directional, params );
            ++mDiagnostics.mSubmittedMaps;

            ctx.EndRender();
        }
    }

    auto ShadowMappingModule::SafeLightDirection( core::float3 direction ) -> core::float3 {
        MKT_BEGIN_PROFILER();
        const core::f32 length2 = glm::dot( direction, direction );
        return length2 > 1e-12f ? direction / glm::sqrt( length2 ) : core::float3{ 0, -1, 0 };
    }

    auto ShadowMappingModule::LightView( core::float3 position, core::float3 direction ) -> core::float4x4 {
        MKT_BEGIN_PROFILER();
        direction = SafeLightDirection( direction );
        const core::float3 up = glm::abs( direction.y ) > .99f ? core::float3{ 0, 0, 1 } : core::float3{ 0, 1, 0 };
        return glm::lookAtRH( position, position + direction, up );
    }

    auto ShadowMappingModule::PointShadowMatrices( core::float3 position, core::f32 radius ) -> eastl::array<core::float4x4, 6> {
        MKT_BEGIN_PROFILER();
        const eastl::array<core::float3, 6> directions{ { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } } };
        const eastl::array<core::float3, 6> ups{ { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } } };

        const core::f32 farPlane = eastl::max( radius, .02f );
        const core::f32 nearPlane = eastl::max( .001f, farPlane * .001f );
        const auto projection{ glm::perspectiveRH_ZO( glm::radians( 90.0f ), 1.0f, nearPlane, farPlane ) };
        
        eastl::array<core::float4x4, 6> result{};

        for ( core::usize i{}; i < 6; ++i ) {
            result[i] = projection * glm::lookAtRH( position, position + directions[i], ups[i] );
        }

        return result;
    }

    auto ShadowMappingModule::SpotShadowMatrix( core::float3 position, core::float3 direction, core::f32 outerCosine, core::f32 radius ) -> core::float4x4 {
        MKT_BEGIN_PROFILER();

        const core::f32 farPlane = eastl::max( radius, .02f );
        const core::f32 nearPlane = eastl::max( .001f, farPlane * .001f );
        const core::f32 angle = glm::acos( eastl::clamp( outerCosine, .001f, .99999f ) );

        return glm::perspectiveRH_ZO( angle * 2, 1.0f, nearPlane, farPlane ) * LightView( position, direction );
    }

    auto ShadowMappingModule::BuildDirectionalCascades( 
        const core::float4x4& inverseProjection,
        const core::float4x4& inverseView, core::f32 
        nearPlane, core::f32 farPlane, core::float3 direction, 
        core::u32 resolution, core::f32 distance ) -> DirectionalCascadeData 
    {
        MKT_BEGIN_PROFILER();

        DirectionalCascadeData result{};

        nearPlane = eastl::max( nearPlane, 1e-4f );
        farPlane = eastl::max( farPlane, nearPlane + 1e-3f );

        const core::f32 end = eastl::min( farPlane, eastl::max( distance, nearPlane + 1e-3f ) );
        
        // Shaders use w as the coverage limit even with a single shadow map.
        result.splits = core::float4{ end };

        // Reconstruct the camera frustum once before fitting each cascade.
        eastl::array<core::float3, 4> nearCorners{};
        eastl::array<core::float3, 4> farCorners{};

        for ( core::i32 i{}; i < 4; ++i ) {
            const core::f32 x{ ( i & 1 ) ? 1.0f : -1.0f };
            const core::f32 y{ ( i & 2 ) ? 1.0f : -1.0f };
            const auto a = inverseProjection * core::float4{ x, y, 0, 1 };

            // An interior depth avoids the near-zero homogeneous w of very distant far planes.
            const auto b = inverseProjection * core::float4{ x, y, 0.5f, 1 };
            nearCorners[i] = core::float3( a ) / a.w;

            const core::float3 interior{ core::float3( b ) / b.w };
            const core::float3 ray{ interior - nearCorners[i] };
            
            farCorners[i] = nearCorners[i] + ray * ( ( -farPlane - nearCorners[i].z ) / ray.z );
        }

        // Fit each split in light space, with overlap for cross-cascade blending.
        const auto rotation{ LightView( {}, direction ) };
        core::f32 previous{ nearPlane };

        for ( core::u32 cascade = 0; cascade < mDirectionalCascadeCount; ++cascade ) {
            const core::f32 fraction = core::f32( cascade + 1 ) / mDirectionalCascadeCount;
            const core::f32 split = .7f * nearPlane * glm::pow( end / nearPlane, fraction ) + .3f * ( nearPlane + ( end - nearPlane ) * fraction );

            result.splits[cascade] = split;
            
            // PBR blends the next map over the final 10% of the current slice.
            // Fit that same overlap into the next cascade so every blend sample is covered.
            const core::f32 previousStart = cascade > 1 ? result.splits[cascade - 2] : nearPlane;
            const core::f32 receiverStart = cascade > 0 ? previous - .1f * ( previous - previousStart ) : nearPlane;
            eastl::array<core::float3, 8> corners{};
            core::float3 center{};

            for ( core::i32 i{}; i < 4; ++i ) {
                corners[i] = glm::mix( nearCorners[i], farCorners[i], ( receiverStart - nearPlane ) / ( farPlane - nearPlane ) );
                corners[i + 4] = glm::mix( nearCorners[i], farCorners[i], ( split - nearPlane ) / ( farPlane - nearPlane ) );
                center += corners[i] + corners[i + 4];
            }

            center /= 8.0f;
            core::f32 radius{};

            for ( const auto& corner: corners ) {
                radius = eastl::max( radius, glm::length( corner - center ) );
            }

            // Tardif's stable sphere footprint. Radius is measured before the camera's
            // world transform, so a camera orbit cannot resize the orthographic footprint.
            // https://alextardif.com/shadowmapping.html
            // https://therealmjp.github.io/posts/shadow-maps/
            radius = eastl::max( .1f, glm::ceil( radius * 16.0f ) / 16.0f );

            const core::f32 mapSize{ as<core::f32>( eastl::max( resolution, 4u ) ) };
            
            // Reserve one texel around the fitted sphere BEFORE computing the snap grid.
            // Padding afterward would make the snap interval differ from the actual texel width.
            radius *= mapSize / ( mapSize - 2.0f );
            const core::f32 texel = 2 * radius / mapSize;
            const auto lightCenter = core::float3( rotation * inverseView * core::float4( center, 1 ) );
            const core::f32 x = glm::round( lightCenter.x / texel );
            const core::f32 y = glm::round( lightCenter.y / texel );
            core::f32 zMin = eastl::numeric_limits<core::f32>::max();
            core::f32 zMax = -zMin;

            for ( const auto& corner: corners ) {
                const core::f32 z = ( rotation * inverseView * core::float4( corner, 1 ) ).z;
                zMin = eastl::min( zMin, z );
                zMax = eastl::max( zMax, z );
            }

            // Include casters upstream of the receiver slice, including off-screen geometry.
            const core::f32 padding = eastl::max( distance, 10.0f );

            // Centered bounds avoid cancellation in (x + radius) - (x - radius)
            // far from the origin. Apply the snapped translation directly in NDC.
            auto projection{ glm::orthoRH_ZO( -radius, radius, -radius, radius, -zMax - padding, -zMin + padding ) };

            projection[3].x = -2.0f * x / mapSize;
            projection[3].y = -2.0f * y / mapSize;
            
            result.matrices[cascade] = projection * rotation;
            
            previous = split;
        }

        return result;
    }
}// namespace mikoto::renderer
