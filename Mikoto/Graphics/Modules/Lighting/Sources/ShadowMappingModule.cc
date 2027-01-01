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

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/HairModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Landscape/GrassModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>

#include <Logging/Logger.hh>

#include <Scene/Component.hh>
#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::rhi;
    using namespace core;

    // =================================================
    // Shadow maps
    // =================================================

    // https://graphics-programming.org/blog/virtual-shadow-maps
    // https://gamedev.net/tutorials/programming/graphics/contact-hardening-soft-shadows-made-fast-r4906#section-1

    static constexpr core::u32 kMissingTexture{ ~core::u32{} };

    // Matches kShadow* in base/ShadowMap_Helpers.slang.
    static constexpr core::u32 kSoftBit{ 1u << 0 };
    static constexpr core::u32 kKeptShift{ 8 };
    static constexpr core::u32 kNoiseShift{ 16 };
    static constexpr core::u32 kNoiseMask{ 0xffffu };
    static constexpr core::u32 kGrassLayerSlot{ 4 };
    static constexpr core::u32 kSunLayerSlot{ 5 };

    // Low quality leaves the last cascade out.
    static constexpr core::u32 kLowCascades{ 3 };

    // Cascades close to the camera, and how far along the light a kept map reaches beyond its sphere at least, in meters.
    static constexpr core::u32 kNearCascades{ 2 };
    static constexpr core::f32 kFewestKeptPadding{ 16.0f };

    // Texels around a cascade that only the filter reads.
    static constexpr core::u32 kCascadeBorder{ 1 };

    static constexpr core::u32 kFullscreenVertices{ 3 };

    // How cascades divide the shadow distance: mostly by ratios, so texels keep the same size on screen.
    static constexpr core::f32 kFirstSplitDistance{ 1.0f };// Meters.
    static constexpr core::f32 kSplitLogarithmicShare{ .85f };

    ShadowMappingModule::ShadowMappingModule( ShadowMapQuality quality ) {
        SetQuality( quality );
    }

    auto ShadowMappingModule::SetQuality( const ShadowMapQuality quality ) -> void {
        switch ( quality ) {
            case ShadowMapQuality::eLow:
                mDirectionalSize = 1024;
                break;
            case ShadowMapQuality::eHigh:
                mDirectionalSize = 3072;
                break;
            case ShadowMapQuality::eUltra:
                mDirectionalSize = 4096;
                break;
            default:
                mDirectionalSize = 2048;
                break;
        }

        mQuality = quality;
        mPages.SetQuality( quality );
        mLamps.SetQuality( quality );
    }

    static auto GetShadowPipelineDescription() -> FGPipelineDescription {
        return FGPipelineDescription{}
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .SetDepthFormat( rhi::Format::eD32 );
    }

    // Casters nearer to the sun than a cascade reaches still shade it: they are drawn at its near plane.
    static auto GetSunPipelineDescription() -> FGPipelineDescription {
        return GetShadowPipelineDescription().SetDepthClamp( true );
    }

    static auto CreateShadowClusterPipelines( FrameGraph &graph ) -> ShadowClusterPipelines {
        const auto create{ [&]( const char *name, const char *mesh, const char *pixel, const bool isSun ) {
            return graph.Create( ( isSun ? GetSunPipelineDescription() : GetShadowPipelineDescription() )
                .SetName( name )
                .PushShader( mesh, FGStageType::eMesh )
                .PushShader( pixel, FGStageType::ePixel ) );
        } };

        return ShadowClusterPipelines{
            .mLocal = { create( "ShadowClusters_Opaque", "VirtualShadowOpaque_Mesh.slang", "ShadowOpaque_Frag.slang", false ),
                create( "ShadowClusters_Coverage", "VirtualShadowCoverage_Mesh.slang", "DirLightShadows_Frag.slang", false ) },
            .mDirectional = { create( "ShadowClusters_DirectionalOpaque", "VirtualShadowOpaqueDirectional_Mesh.slang", "ShadowOpaqueDirectional_Frag.slang", true ),
                create( "ShadowClusters_DirectionalCoverage", "VirtualShadowCoverage_Mesh.slang", "DirLightShadowsDirectional_Frag.slang", true ) },
        };
    }

    auto CreateShadowCasterPipelines( FrameGraph &graph, const char *prefix ) -> ShadowCasterPipelines {
        const auto create{ [&]( const char *name, const char *vertex, const char *pixel, const bool isSun ) {
            auto description{ isSun ? GetSunPipelineDescription() : GetShadowPipelineDescription() };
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
            create( "StaticOpaque", "ShadowOpaqueStatic_Vert.slang", "ShadowOpaque_Frag.slang", false ),
            create( "CachedOpaque", "ShadowOpaqueCached_Vert.slang", "ShadowOpaque_Frag.slang", false ),
            create( "Coverage", "DirLightShadows_Vert.slang", "DirLightShadows_Frag.slang", false ),
        };
        pipelines.mDirectional = {
            create( "DirectionalStatic", "ShadowOpaqueDirectional_Vert.slang", "ShadowOpaqueDirectional_Frag.slang", true ),
            create( "DirectionalCached", "ShadowOpaqueDirectionalCached_Vert.slang", "ShadowOpaqueDirectional_Frag.slang", true ),
            create( "DirectionalCoverage", "DirLightShadows_Vert.slang", "DirLightShadowsDirectional_Frag.slang", true ),
        };

        return pipelines;
    }

    auto DrawShadowCasters( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewBatch &casters, const core::u32 view,
        const eastl::array<FGPipelineHandle, kGeometryLightPathCount> &pipelines, ShadowDrawParameters &parameters ) -> core::u32 {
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
        core::u32 submitted{};

        for ( core::u32 path{}; path < kGeometryLightPathCount; ++path ) {
            const auto draws{ table.mFirstDraw[path + 1] - table.mFirstDraw[path] };

            if ( draws == 0 ) {
                continue;
            }

            parameters.mPositions = path == core::as<core::u32>( GeometryLightPath::eCached ) ? cachedPositions : arenaPositions;

            context.Bind( pipelines[path] );
            context.SetParameters( parameters );
            casters.Draw( context, scene, view, static_cast<GeometryLightPath>( path ) );
            submitted += draws;
        }

        return submitted;
    }

    auto DrawShadowClusters( RasterContext &context, const VirtualCulling &clusters, const core::u32 view, const eastl::array<FGPipelineHandle, 2> &pipelines,
        ShadowDrawParameters &parameters ) -> void {
        parameters.mCapacity = clusters.GetCapacity();

        for ( const auto list: { VirtualList::eOpaque, VirtualList::eMask } ) {
            parameters.mInstances = clusters.GetClusters( context, VirtualPhase::eFirst, view, list );
            parameters.mPositions = clusters.GetHead( context, VirtualPhase::eFirst, view, list );
            context.Bind( pipelines[core::as<core::usize>( list )] );
            context.SetParameters( parameters );
            clusters.Draw( context, VirtualPhase::eFirst, view, list );
        }
    }

    auto ReadShadowMaps( FGTask &task, const ShadowMapInfo &shadows ) -> void {
        task.Reads( shadows.mRecordsBuffer );

        for ( const auto map: shadows.mMaps ) {
            if ( map.mHandle ) {
                task.Reads( map );
            }
        }

        for ( const auto pages: { shadows.mPages.mFrame, shadows.mPages.mTable, shadows.mPages.mPool } ) {
            if ( pages.mHandle ) {
                task.Reads( pages );
            }
        }
    }

    auto HasLampShadows( const scene::World *world ) -> bool {
        return HasShadowLight( world, LightType::ePoint ) || HasShadowLight( world, LightType::eSpot ) || HasShadowLight( world, LightType::eAreaLight );
    }

    auto ReadSunLayers( FGTask &task, const ShadowMapInfo &shadows ) -> void {
        for ( const auto &layers: { shadows.mSunLayers, shadows.mGrassLayers } ) {
            for ( const auto layer: layers ) {
                if ( layer.mHandle ) {
                    task.Reads( layer );
                }
            }
        }
    }

    auto HasSoftShadows( const ShadowMapQuality quality ) -> bool {
        return quality == ShadowMapQuality::eHigh || quality == ShadowMapQuality::eUltra;
    }

    auto HasShadowLight( const scene::World *world, const LightType type, const core::u32 slot ) -> bool {
        const auto index{ core::as<core::usize>( type ) };

        if ( !world ) {
            return false;
        }

        const auto &counts{ world->GetRenderState()->GetLights().mShadowLights };
        return index < counts.size() && slot < counts[index];
    }

    auto ShadowMappingModule::Prepare( const ViewFrame &frame, const HairModule &hair ) -> void {
        // A traced world needs none, but for raster-lit terrain and what is seen through water.
        const bool isNeeded{ !frame.mKey.mPathTracing || frame.mKey.mWaterRefractionPlanes != 0 ||
                             ( frame.mWorld && frame.mWorld->HasAny<scene::LandscapeComponent>() ) };
        const auto *scene{ isNeeded ? frame.mWorld : nullptr };

        if ( scene != mScene ) {
            ForgetMaps();
        }

        auto *geometry{ scene ? MKT_ADDRESSOF( scene->GetRenderState()->GetGeometry() ) : nullptr };
        mScene = scene;
        mCamera = frame.mCamera;
        mCascadesDistance = math::Clamp( frame.mSettings.mShadowDistance, kMinimumShadowDistance, kMaximumShadowDistance );

        mClusters.SetWorld( geometry );
        mPages.SetScene( scene );
        mLamps.SetScene( geometry, hair.GetWorld() );
    }

    auto ShadowMappingModule::ForgetMaps() -> void {
        for ( auto &cascade: mKeptCascades ) {
            cascade.Reset();
        }

        mLamps.Reset();
    }

    auto ShadowMappingModule::Configure( const RenderGraphKey &key ) -> void {
        mVirtualGeometryEnabled = key.mVirtualGeometry;
        mPlantClustersEnabled = key.mPlantClusters;
        mPages.SetVirtualGeometryEnabled( key.mVirtualGeometry, key.mPlantClusters );

        SetQuality( key.mShadowQuality );
        mAreCascadesEnabled = key.mCascadedShadows;
        mMethod = key.mShadowMethod;
        mIsAveraged = key.mTemporal;
        mPages.SetAveraged( key.mTemporal );
    }

    auto ShadowMappingModule::GetCascadeCount() const -> core::u32 {
        return !mAreCascadesEnabled ? 1u : mQuality == ShadowMapQuality::eLow ? kLowCascades : kDirectionalCascades;
    }

    // The pages of a virtual shadow map are kept already, and leave no meshes to the cascades.
    auto ShadowMappingModule::KeepsCascades() const -> bool {
        return mMethod == ShadowMethod::eConventional;
    }

    auto ShadowMappingModule::GetDiagnostics() const -> const ShadowDiagnostics& {
        MKT_BEGIN_PROFILER();
        return mDiagnostics;
    }

    auto ShadowMappingModule::SetShadowLodMaxError( core::f32 texels ) -> void {
        mShadowLodMaxError = glm::max( texels, 0.0f );
    }

    auto ShadowMappingModule::GetShadowLodMaxError() const -> core::f32 {
        return mShadowLodMaxError;
    }

    auto ShadowMappingModule::HasShadows() const -> bool {
        return HasShadowLight( mScene, LightType::eDirectional ) || HasLampShadows( mScene );
    }

    auto ShadowMappingModule::RegisterUploadPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();
        auto& info = graph.GetOrCreate<ShadowMapInfo>();

        info.mRecordsBuffer = graph.Create( FGBufferDescription{}
            .SetName( "ShadowRecords" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetElementsSize( kMaxShadowRecords + kShadowPageRecords, sizeof( ShadowMapParameters ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        graph.AddTask( FGTask::Transfer( "ShadowMaps_Upload", kPassGroup )
            // Orders the CPU light snapshot before the shadow records and caster views.
            .CopySource( graph.GetData<PrepassModuleInfo>().mLightReaches )
            .CopyDestination( info.mRecordsBuffer )
            .Executes( [this]( TransferContext& ctx, core::Blackboard& b ) {
                UploadShadowMaps( ctx, b );
            } ) );
    }

    auto ShadowMappingModule::RegisterShadowMaps( FrameGraph& graph, const core::uint2 resolution ) -> void {
        MKT_BEGIN_PROFILER();

        auto& info = graph.GetOrCreate<ShadowMapInfo>();
        mResolution = resolution;

        info.mDirectionalSize = mDirectionalSize;
        info.mDirectionalCascadeCount = GetCascadeCount();

        // A texel each until a light needs them ( PrepareMaps ): a scene with one sun must not pay for five.
        const auto create{ [&]( const eastl::string &name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( 1 )
                .SetHeight( 1 )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetMultisampling( rhi::Multisampling::eMsaaX1 )
                .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::ShaderResource )
                .SetFormat( rhi::Format::eD32 ) );
        } };

        for ( core::u32 light{}; light < kMaxShadowSuns; ++light ) {
            for ( core::u32 face{}; face < info.mDirectionalCascadeCount; ++face ) {
                info.mDirectional[light][face] = create( string::Format( "DirectionalShadow_{}_{}", light, face ) );
                info.mMaps.push_back( info.mDirectional[light][face] );
            }
        }

        info.mAtlas = create( "LampShadows" );
        info.mMaps.push_back( info.mAtlas );

        if ( KeepsCascades() ) {
            for ( core::u32 kept{}; kept < info.mDirectionalCascadeCount; ++kept ) {
                info.mKept[kept] = create( string::Format( "KeptShadow_{}", kept ) );
            }

            mCopyPipeline = graph.Create( GetShadowPipelineDescription()
                .SetName( "ShadowMaps_CopyKept" )
                .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
                .PushShader( "ShadowKept_Frag.slang", FGStageType::ePixel ) );
        }

        info.mPipelines = CreateShadowCasterPipelines( graph, "ShadowMapping" );

        // One GPU cull for every map: each map is a view of the light draw table.
        mCasters.SetCondition( [this] { return HasShadows(); } );
        mCasters.Register( graph, "ShadowCasters", kPassGroup, core::as<core::u32>( kMaxShadowViews ), GeometryDrawSet::eLight, info.mRecordsBuffer );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            BuildCasterViews( views );
        } );
        info.mViews = &mCasters;

        if ( mVirtualGeometryEnabled ) {
            info.mClusterPipelines = CreateShadowClusterPipelines( graph );
            mClusters.SetCondition( [this] { return HasShadows(); } );
            mClusters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
                BuildCasterViews( views );
            } );
            mClusters.Register( graph, VirtualCullingDescription{
                .mName = "ShadowClusters",
                .mPassGroup = kPassGroup,
                .mMaximumViews = core::as<core::u32>( kMaxShadowViews ),
                .mIsLight = true,
                .mAfter = info.mRecordsBuffer,
            } );
            mClusters.RegisterPhase( graph, VirtualPhase::eFirst );
            mClusters.RegisterReadback( graph );
        }

        if ( mMethod == ShadowMethod::eVirtual ) {
            mPages.Register( graph, info.mRecordsBuffer, resolution );
            info.mPages = graph.GetData<ShadowPagesInfo>();
        }

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto addTask{ [&]( const char *name, const eastl::span<const FGTextureHandle> targets, const bool isKept ) {
            auto render{ FGTask::Raster( name, kPassGroup ) };

            for ( const auto target: targets ) {
                if ( target.mHandle ) {
                    render.DepthAttachment( target );
                }
            }

            UseGeometryScene( render, scene, FGPipelineStage::eVertexShader );
            mCasters.Use( render, FGPipelineStage::eVertexShader );

            render.Reads( FGPipelineStage::eVertexShader, info.mRecordsBuffer )
                .IndexBuffer( scene.mIndexBuffer )
                .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer );

            if ( mVirtualGeometryEnabled ) {
                UseGeometryScene( render, scene, FGPipelineStage::eMeshShader );
                render.Reads( FGPipelineStage::eMeshShader, info.mRecordsBuffer );
                mClusters.Use( render, FGPipelineStage::eMeshShader );
            }

            if ( !isKept ) {
                for ( const auto kept: info.mKept ) {
                    if ( kept.mHandle ) {
                        render.Reads( kept );
                    }
                }
            }

            graph.AddTask( render.RunsWhen( [this] { return HasShadows(); } )
                .Executes( [this, isKept]( RasterContext& ctx, core::Blackboard& b ) {
                    RenderShadowMaps( ctx, b, isKept );
                } ) );
        } };

        if ( KeepsCascades() ) {
            addTask( "ShadowMaps_Keep", info.mKept, true );
        }

        addTask( "ShadowMaps_Render", info.mMaps, false );
    }

    auto ShadowMappingModule::PrepareMaps( FGResourcePreparationContext &context, const ShadowMapInfo &info ) const -> void {
        for ( core::u32 light{}; light < kMaxShadowSuns; ++light ) {
            if ( HasShadowLight( mScene, LightType::eDirectional, light ) ) {
                for ( core::u32 face{}; face < info.mDirectionalCascadeCount; ++face ) {
                    context.ResizeTexture( info.mDirectional[light][face], mDirectionalSize, mDirectionalSize );
                }
            }
        }

        if ( HasShadowLight( mScene, LightType::eDirectional ) ) {
            for ( const auto kept: info.mKept ) {
                if ( kept.mHandle ) {
                    context.ResizeTexture( kept, mDirectionalSize, mDirectionalSize );
                }
            }
        }

        if ( HasLampShadows( mScene ) ) {
            const auto size{ mLamps.GetAtlasSize() };
            context.ResizeTexture( info.mAtlas, size.x, size.y );
        }
    }

    // The whole of a square texture.
    static auto GetWholeMap( const core::u32 size ) -> KeptCascade::Pieces {
        const auto side{ core::as<core::i32>( size ) };
        return { ShadowPiece{ .mArea = { .mLast = { side, side } } } };
    }

    auto ShadowMappingModule::AddSun( TransferContext &context, ShadowMapInfo &shadows, const LightParameters &light ) -> void {
        const auto slot{ light.mShadowSlot };
        const auto id{ core::as<core::u32>( light.mShadowIndex ) };
        auto &record{ mRecords[id] };

        if ( !mCamera || slot >= kMaxShadowSuns ) {
            return;
        }

        const core::float3 direction{ light.mDirection };
        const auto cascades{ BuildDirectionalCascades( glm::inverse( mCamera->GetProjection() ), glm::inverse( mCamera->GetViewMatrix() ),
            mCamera->GetNearPlane(), mCamera->GetFarPlane(), direction, mDirectionalSize, mCascadesDistance ) };
        record.mCascadeSplits = cascades.splits;
        record.mPositionRange.w = mCamera->GetNearPlane();
        record.mFaceCount = shadows.mDirectionalCascadeCount;

        // Directional bias is in meters. Convert separately for each
        // cascade in the shader so padded light depth ranges cannot
        // turn a small precision offset into detached car-sized gaps.
        record.mBias = { .002f, .008f, light.mPadding, 1.0f };
        shadows.mDirectionalRecords[slot] = id;
        shadows.mDirectionalToLight[slot] = -direction;
        shadows.mDirectionalTangents[slot] = light.mPadding;

        // One sun has a virtual shadow map: the first.
        if ( mMethod == ShadowMethod::eVirtual && !shadows.mHasPages && mPages.IsPlanned() ) {
            shadows.mHasPages = true;
            eastl::array<core::float4x4, kShadowPageLevels> matrices{};
            mPages.Prepare( *mCamera, LightView( {}, direction ), light.mPadding, mResolution, matrices );
            record.mPages = context.GetAddress( shadows.mPages.mFrame );

            for ( core::u32 level{}; level < kShadowPageLevels; ++level ) {
                mRecords[kMaxShadowRecords + level / kShadowRecordFaces].mViewProjection[level % kShadowRecordFaces] = matrices[level];
            }

            context.Upload( shadows.mRecordsBuffer, kMaxShadowRecords * sizeof( ShadowMapParameters ), mRecords.data() + kMaxShadowRecords,
                kShadowPageRecords * sizeof( ShadowMapParameters ) );
        }

        const auto getLayer{ [&]( const eastl::array<FGTextureHandle, kSunLayers> &layers ) {
            return slot < layers.size() && layers[slot].mHandle ? context.GetSRV( layers[slot] ) : kMissingTexture;
        } };
        record.mTextureIDs[kGrassLayerSlot] = getLayer( shadows.mGrassLayers );
        record.mTextureIDs[kSunLayerSlot] = getLayer( shadows.mSunLayers );

        for ( core::u32 face{}; face < record.mFaceCount; ++face ) {
            const auto target{ shadows.mDirectional[slot][face] };
            record.mTextureIDs[face] = context.GetSRV( target );
            record.mViewProjection[face] = cascades.matrices[face];

            View view{
                .mTarget = target,
                .mRecord = id,
                .mFace = face,
                .mSize = mDirectionalSize,
                .mPieces = GetWholeMap( mDirectionalSize ),
                .mIsSun = true,
                .mHasMeshes = record.mPages == 0,
            };

            if ( slot == 0 && KeepsCascades() ) {
                // They take turns where something makes several of them anew.
                auto &kept{ mKeptCascades[face] };
                kept.Update( cascades.fits[face], mScene->GetRenderState()->GetGeometry(), mFrameIndex % kKeptCascades == face );
                record.mViewProjection[face] = kept.GetMatrix();

                for ( const auto &area: kept.GetAreas() ) {
                    auto part{ view };
                    part.mTarget = shadows.mKept[face];
                    part.mPieces = kept.GetPieces( area );
                    part.mArea = kept.GetAreaMatrix( area );
                    part.mCasters = kGeometryCullStillBit;
                    mViews.push_back( part );
                }

                if ( kept.GetAreas().empty() ) {
                    record.mFlags |= 1u << ( kKeptShift + face );
                    ++mDiagnostics.mKeptMaps;
                }

                view.mCasters = kGeometryCullMovingBit;
                view.mKept = face;
            }

            view.mArea = record.mViewProjection[face];
            mViews.push_back( view );

            if ( slot == 0 ) {
                mDiagnostics.mCascadeEnds[face] = cascades.splits[face];
                mDiagnostics.mCascadeTexels[face] = 2.0f * cascades.fits[face].mRadius / core::as<core::f32>( mDirectionalSize );
            }
        }
    }

    // How wide a lamp is for the edges of its shadows, and what of the space around it nothing may cast from.
    static auto GetLampSize( const LightParameters &light ) -> core::f32 {
        if ( light.mActiveLightType != core::as<core::i32>( LightType::eAreaLight ) ) {
            return light.mActiveLightType == core::as<core::i32>( LightType::ePoint ) ? light.mPadding : 0.0f;
        }

        switch ( static_cast<AreaLightShape>( core::as<core::u32>( light.mPosition.w ) ) ) {
            case AreaLightShape::eRectangle:
                return glm::sqrt( light.mAreaAxisX.w * light.mAreaAxisY.w );
            case AreaLightShape::eTube:
                return glm::sqrt( ( light.mAreaAxisX.w + light.mPadding ) * light.mPadding );
            default:
                return light.mPadding;
        }
    }

    auto ShadowMappingModule::AddLamps( TransferContext &context, ShadowMapInfo &shadows, const PrepassModuleInfo &lights ) -> void {
        // A body as large as its light still lets it out.
        constexpr core::f32 kClearanceShare{ 1.05f };
        // A panel stands on what it belongs to.
        constexpr core::f32 kPanelOffset{ .01f };

        eastl::array<const LightParameters *, kMaxShadowLamps> ranked{};
        eastl::vector<ShadowLamp> lamps{};

        for ( core::u32 index{}; index < lights.mActiveLightCount; ++index ) {
            const auto &light{ lights.mCpuLights[index] };

            if ( light.mShadowIndex >= core::as<core::i32>( kMaxShadowSuns ) ) {
                ranked[light.mShadowIndex - kMaxShadowSuns] = &light;
            }
        }

        const auto height{ core::as<core::f32>( eastl::max( mResolution.y, 1u ) ) };

        for ( const auto *light: ranked ) {
            if ( !light || !mCamera ) {
                break;
            }

            const auto index{ core::as<core::usize>( light - lights.mCpuLights ) };
            const auto type{ static_cast<LightType>( light->mActiveLightType ) };
            const bool isPanel{ type == LightType::eAreaLight && static_cast<AreaLightShape>( core::as<core::u32>( light->mPosition.w ) ) == AreaLightShape::eRectangle };
            const bool isOneSided{ isPanel && light->mDirection.w == 0.0f };
            const core::float3 direction{ light->mDirection };

            lamps.push_back( ShadowLamp{
                .mObject = lights.mCpuLightObjects[index],
                .mLeftOutObject = lights.mCpuLightBodies[index],
                .mRecord = core::as<core::u32>( light->mShadowIndex ),
                .mType = type,
                .mPosition = core::float3{ light->mPosition } + ( isOneSided ? direction * kPanelOffset : core::float3{ 0.0f } ),
                .mDirection = type == LightType::ePoint ? core::float3{ 0.0f } : direction,
                .mRange = GetLightReach( *light ),
                .mOuterCosine = light->mOuterCutOff,
                .mClearance = isPanel ? 0.0f : light->mPadding * kClearanceShare,
                .mIsOneSided = isOneSided,
                .mScreenShare = GetLightScreenShare( *light, *mCamera ) * height,
            } );
        }

        if ( !mCamera ) {
            return;
        }

        mLamps.Update( lamps, *mCamera );
        const auto atlas{ context.GetSRV( shadows.mAtlas ) };

        for ( const auto &maps: mLamps.GetMaps() ) {
            const auto &light{ *ranked[maps.mRecord - kMaxShadowSuns] };
            auto &record{ mRecords[maps.mRecord] };
            record.mLightType = light.mActiveLightType;
            record.mPositionRange = maps.mPositionRange;
            record.mFaceCount = maps.mFaceCount;
            record.mAtlas = atlas;
            record.mBias = { .00003f, .00015f, GetLampSize( light ), maps.mStrength };
            record.mFlags |= maps.mKeptFaces << kKeptShift;

            // A panel's shadows would look wrong with hard edges at any quality that can afford it.
            const bool isArea{ light.mActiveLightType == core::as<core::i32>( LightType::eAreaLight ) };
            record.mFlags |= record.mBias.z > 0.0f && ( HasSoftShadows( mQuality ) || ( isArea && mQuality != ShadowMapQuality::eLow ) ) ? kSoftBit : 0u;

            for ( core::u32 face{}; face < maps.mFaceCount; ++face ) {
                record.mTextureIDs[face] = maps.mTiles[face];
                record.mViewProjection[face] = maps.mViewProjection[face];
                mDiagnostics.mKeptMaps += ( maps.mKeptFaces >> face ) & 1u;
            }

            ++mDiagnostics.mMappedLights[light.mActiveLightType];
        }

        for ( const auto &draw: mLamps.GetDraws() ) {
            const glm::ivec2 place{ draw.mTile.mPlace };
            const auto side{ core::as<core::i32>( draw.mTile.mSize ) };

            mViews.push_back( View{
                .mTarget = shadows.mAtlas,
                .mRecord = draw.mRecord,
                .mFace = draw.mFace,
                .mSize = draw.mTile.mSize,
                .mPieces = { ShadowPiece{ .mArea = { .mFirst = place, .mLast = place + side }, .mShift = place } },
                .mArea = draw.mViewProjection,
                .mLeftOutObject = draw.mLeftOutObject,
            } );
            shadows.mLocalViews.push_back( LocalShadowView{
                .mTile = draw.mTile,
                .mRecord = draw.mRecord,
                .mFace = draw.mFace,
                .mViewProjection = draw.mViewProjection,
                .mPositionRange = draw.mPositionRange,
            } );
        }
    }

    auto ShadowMappingModule::UploadShadowMaps( TransferContext& ctx, core::Blackboard& b ) -> void {
        MKT_BEGIN_PROFILER();

        auto& shadows = b.Get<ShadowMapInfo>();
        const auto& lights{ b.Get<PrepassModuleInfo>() };

        mViews.clear();
        shadows.mRecordCount = 0;
        shadows.mDirectionalRecords.fill( ~core::u32{} );
        shadows.mLocalViews.clear();
        shadows.mHasPages = false;
        mDiagnostics = {};
        ++mFrameIndex;

        if ( !mScene || !lights.mCpuLights ) {
            mPages.Skip();
            return;
        }

        // Maps drawn while meshes were hidden hold none.
        if ( const auto isVisible{ b.Get<GeometrySceneInfo>().mMeshesVisible }; isVisible != mAreMeshesVisible ) {
            mAreMeshesVisible = isVisible;
            ForgetMaps();
        }

        mRecords = {};
        shadows.mRecordCount = glm::min( lights.mShadowRecordCount, kMaxShadowRecords );

        for ( auto &record: mRecords ) {
            record.mFlags = mIsAveraged ? ( mFrameIndex & kNoiseMask ) << kNoiseShift : 0u;
        }

        for ( core::u32 index = 0; index < lights.mActiveLightCount; ++index ) {
            const auto& light = lights.mCpuLights[index];

            if ( light.mActiveLightType < 0 || core::as<core::usize>( light.mActiveLightType ) >= mDiagnostics.mActiveLights.size() ) {
                continue;
            }

            ++mDiagnostics.mActiveLights[light.mActiveLightType];

            if ( light.mShadowIndex < 0 || light.mActiveLightType != core::as<core::i32>( LightType::eDirectional ) ) {
                continue;
            }

            AddSun( ctx, shadows, light );
            ++mDiagnostics.mMappedLights[light.mActiveLightType];
        }

        AddLamps( ctx, shadows, lights );

        if ( !shadows.mHasPages ) {
            mPages.Skip();
        }

        mDiagnostics.mPages = mPages.GetStatistics();

        if ( shadows.mRecordCount ) {
            ctx.Upload( shadows.mRecordsBuffer, 0, mRecords.data(), shadows.mRecordCount * sizeof( ShadowMapParameters ) );
        }
    }

    auto ShadowMappingModule::BuildCasterViews( eastl::vector<GeometryCullView> &views ) const -> void {
        // Each light's actual clip volume, including the upstream depth padding of
        // directional cascades. Camera visibility is not a caster test.
        for ( const auto &view: mViews ) {
            auto cull{ MakeGeometryCullView( view.mArea,
                kGeometryCullLodBit | view.mCasters | ( mVirtualGeometryEnabled ? kGeometryCullVirtualBit : 0u ) | ( mPlantClustersEnabled ? kGeometryCullPlantsBit : 0u ) ) };

            // Levels of detail follow the whole map, however little of it is drawn.
            cull.mViewProjection = mRecords[view.mRecord].mViewProjection[view.mFace];
            cull.mWidth = view.mSize;
            cull.mHeight = view.mSize;
            cull.mLodError = mShadowLodMaxError;
            cull.mLeftOutObject = view.mLeftOutObject;

            // What stands between the sun and the near plane casts, too.
            if ( view.mIsSun ) {
                constexpr core::usize kNearPlane{ 4 };
                cull.mPlanes[kNearPlane] = core::float4{ 0.0f, 0.0f, 0.0f, 1.0f };
            }

            // Nothing is inside: its place in the batch stays, so that views and maps count alike.
            if ( !view.mHasMeshes ) {
                cull.mPlanes.fill( core::float4{ 0.0f, 0.0f, 0.0f, -1.0f } );
            }

            views.push_back( cull );
        }
    }

    auto ShadowMappingModule::RenderShadowMaps( RasterContext& ctx, core::Blackboard& b, const bool isKept ) -> void {
        MKT_BEGIN_PROFILER();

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

            if ( ( view.mCasters == kGeometryCullStillBit ) != isKept ) {
                continue;
            }

            for ( const auto &piece: view.mPieces ) {
                const auto &area{ piece.mArea };
                const rhi::Rect rect{ area.mFirst.x, area.mLast.x, area.mFirst.y, area.mLast.y };
                const core::float2 start{ piece.mShift };
                const auto side{ core::as<core::f32>( view.mSize ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rect )
                    .AddDepthTarget( view.mTarget, rhi::LoadOp::eClear ) );
                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewport( Viewport( start.x, start.x + side, start.y, start.y + side, 0, 1 ) )
                    .AddScissorRect( rect ) );

                if ( view.mKept < shadows.mKept.size() ) {
                    // Matches Parameters in ShadowKept_Frag.slang.
                    struct Parameters {
                        core::uint2 mShift{};
                        core::u32 mMap{};
                        core::u32 mSize{};
                    };

                    ctx.Bind( mCopyPipeline );
                    ctx.SetParameters( Parameters{
                        .mShift = mKeptCascades[view.mKept].GetShift(),
                        .mMap = ctx.GetSRV( shadows.mKept[view.mKept] ),
                        .mSize = view.mSize,
                    } );
                    ctx.Draw( kFullscreenVertices );
                }

                if ( view.mHasMeshes ) {
                    // Directional maps store the rasterizer's projected depth; local lights export radial depth.
                    params.mRecord = view.mRecord;
                    params.mFace = view.mFace;
                    mDiagnostics.mSubmittedBatches += DrawShadowCasters( ctx, scene, mCasters, index,
                        view.mIsSun ? shadows.mPipelines.mDirectional : shadows.mPipelines.mLocal, params );

                    if ( mVirtualGeometryEnabled && mClusters.IsActive() ) {
                        DrawShadowClusters( ctx, mClusters, index, view.mIsSun ? shadows.mClusterPipelines.mDirectional : shadows.mClusterPipelines.mLocal, params );
                    }
                }

                ctx.EndRender();
            }

            ++mDiagnostics.mSubmittedMaps;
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

    auto ShadowMappingModule::BuildDirectionalCascades( 
        const core::float4x4& inverseProjection,
        const core::float4x4& inverseView, core::f32 
        nearPlane, core::f32 farPlane, core::float3 direction, 
        core::u32 resolution, core::f32 distance ) -> DirectionalCascadeData 
    {
        MKT_BEGIN_PROFILER();

        DirectionalCascadeData result{};
        const auto cascadeCount{ GetCascadeCount() };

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

        // The first map starts splitting at a meter: hardly anything is closer, and what is uses it too.
        const core::f32 first{ glm::clamp( kFirstSplitDistance, nearPlane, glm::max( nearPlane, end * .5f ) ) };

        for ( core::u32 cascade = 0; cascade < cascadeCount; ++cascade ) {
            const core::f32 fraction = core::as<core::f32>( cascade + 1 ) / core::as<core::f32>( cascadeCount );
            const core::f32 split = glm::mix( first + ( end - first ) * fraction, first * glm::pow( end / first, fraction ), kSplitLogarithmicShare );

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
            
            const float3 worldCenter{ inverseView * core::float4( center, 1 ) };

            // A kept map moves in larger steps, so its view needs more room around the sphere. Its depth does, too: a
            // small one would be drawn anew every few steps of the camera.
            result.fits[cascade] = CascadeFit{
                .mRotation = rotation,
                .mCenter = worldCenter,
                .mRadius = radius * mapSize / ( mapSize - 2.0f * core::as<core::f32>( KeptCascade::GetBorder() ) ),
                .mPadding = eastl::max( radius, kFewestKeptPadding ),
                .mSize = resolution,
                .mIsNear = cascade < kNearCascades,
            };

            // Reserve one texel around the fitted sphere BEFORE computing the snap grid.
            // Padding afterward would make the snap interval differ from the actual texel width.
            radius *= mapSize / ( mapSize - 2.0f * core::as<core::f32>( kCascadeBorder ) );
            const core::f32 texel = 2 * radius / mapSize;
            const auto lightCenter = core::float3( rotation * core::float4( worldCenter, 1 ) );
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

    // =================================================
    // Shadows of the sun
    // =================================================

    // Matches kImageGroupWidth and kImageGroupHeight in base/ShaderConstants.slang.
    static constexpr u32 kGroupSide{ 8 };

    // As in SunShadowFinish_Comp.slang.
    static constexpr u32 kNoGrass{ ~u32{} };
    static constexpr u32 kSmoothBit{ 1u << 0 };

    static auto CreateImage( FrameGraph &graph, const eastl::string &name, const rhi::Format format ) -> FGTextureHandle {
        // A texel until a sun needs it ( PrepareImages ).
        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( 1 )
            .SetHeight( 1 )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess |
                rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::CopyDest ) );
    }

    SunShadowModule::SunShadowModule( const uint2 size )
        : mSize{ size } {
    }

    auto SunShadowModule::Prepare( const ViewFrame &frame ) -> void {
        if ( frame.mWorld != mScene ) {
            ResetHistory();
        }

        mScene = frame.mWorld;
        mContactLength = frame.mSettings.mContactShadowsEnabled ? glm::clamp( frame.mSettings.mContactShadowLength, 0.0f, kMaximumContactShadow ) : 0.0f;
    }

    auto SunShadowModule::Configure( const RenderGraphKey &key ) -> void {
        mIsAveraged = key.mTemporal;
        mIsSoft = HasSoftShadows( key.mShadowQuality );
    }

    auto SunShadowModule::ResetHistory() -> void {
        mHasHistory.fill( false );
    }

    auto SunShadowModule::HasSun( const u32 sun ) const -> bool {
        return HasShadowLight( mScene, LightType::eDirectional, sun );
    }

    auto SunShadowModule::HasGround() const -> bool {
        return mScene && mScene->HasAny<scene::LandscapeComponent>();
    }

    auto SunShadowModule::CreateLayers( FrameGraph &graph, const bool usesRays ) -> void {
        auto &info{ graph.GetOrCreate<SunShadowInfo>() };
        auto &shadows{ graph.GetOrCreate<ShadowMapInfo>() };
        const auto *grass{ graph.TryGetData<GrassModuleInfo>() };

        for ( u32 sun{}; sun < kSunLayers; ++sun ) {
            auto &images{ info.mSuns[sun] };
            images.mVisibility = CreateImage( graph, string::Format( "SunShadow_Visibility_{}", sun ), rhi::Format::eRG16_FLOAT );
            shadows.mSunLayers[sun] = CreateImage( graph, string::Format( "SunShadow_Layer_{}", sun ), rhi::Format::eRG32_FLOAT );

            if ( grass && grass->mGrassContactDepth.mHandle ) {
                shadows.mGrassLayers[sun] = CreateImage( graph, string::Format( "SunShadow_GrassLayer_{}", sun ), rhi::Format::eRG32_FLOAT );
            }

            if ( usesRays ) {
                images.mAccumulated = CreateImage( graph, string::Format( "SunShadow_Accumulated_{}", sun ), rhi::Format::eRGBA16_FLOAT );
                images.mHistory = CreateImage( graph, string::Format( "SunShadow_History_{}", sun ), rhi::Format::eRGBA16_FLOAT );
            }
        }
    }

    auto SunShadowModule::PrepareImages( FGResourcePreparationContext &context, const Blackboard &blackboard ) const -> void {
        const auto *info{ blackboard.TryGet<SunShadowInfo>() };

        if ( !info ) {
            return;
        }

        const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

        for ( u32 sun{}; sun < kSunLayers; ++sun ) {
            if ( !HasSun( sun ) ) {
                continue;
            }

            const auto &images{ info->mSuns[sun] };

            const auto grass{ HasGround() ? shadows.mGrassLayers[sun] : FGTextureHandle{} };

            for ( const auto image: { images.mVisibility, images.mAccumulated, images.mHistory, shadows.mSunLayers[sun], grass } ) {
                if ( image.mHandle ) {
                    context.ResizeTexture( image, mSize.x, mSize.y );
                }
            }
        }
    }

    auto SunShadowModule::RegisterPasses( FrameGraph &graph, RayTracingModule *rays ) -> void {
        MKT_BEGIN_PROFILER();

        mRays = rays;
        mEvaluatePipeline = graph.CreateCompute( "SunShadow_EvaluatePipeline", "SunShadowEvaluate_Comp.slang" );
        mFinishPipeline = graph.CreateCompute( "SunShadow_FinishPipeline", "SunShadowFinish_Comp.slang" );

        if ( rays ) {
            mAccumulatePipeline = graph.CreateCompute( "SunShadow_AccumulatePipeline", "SunShadowAccumulate_Comp.slang" );
            RegisterRays( graph, *rays );
        }

        for ( u32 sun{}; sun < kSunLayers; ++sun ) {
            RegisterEvaluation( graph, sun );

            if ( rays ) {
                RegisterAccumulation( graph, sun );
            }

            RegisterFinish( graph, sun );
        }
    }

    auto SunShadowModule::RegisterRays( FrameGraph &graph, RayTracingModule &rays ) -> void {
        // Matches SunShadowRayFrame in base/SunShadowRays.slang.
        struct alignas( 16 ) Sun {
            float3 mToLight{};
            f32 mTangent{};
            u32 mOutput{};
            eastl::array<u32, 3> mPadding{};
        };
        struct alignas( 16 ) Frame {
            u64 mCamera{};
            u32 mDepth{};
            u32 mCount{};
            u32 mSamples{};
            u32 mFrame{};
            uint2 mSize{};
            u32 mMeshDistance{};
            eastl::array<u32, 3> mPadding{};
            eastl::array<Sun, kSunLayers> mSuns{};
        };

        auto &info{ graph.GetOrCreate<SunShadowInfo>() };
        info.mRayFrame = graph.Create( FGBufferDescription{}
            .SetName( "SunShadow_RayFrame" )
            .SetSizeBytes( sizeof( Frame ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        graph.AddTask( FGTask::Transfer( "SunShadow_Upload", kPassGroup )
            // Orders it after the suns are known.
            .CopySource( graph.GetData<ShadowMapInfo>().mRecordsBuffer )
            .CopyDestination( info.mRayFrame )
            .RunsWhen( [this] { return HasSun( 0 ); } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<SunShadowInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

                Frame frame{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mSamples = mRays->GetShadowSamples(),
                    .mFrame = mFrame,
                    .mSize = mSize,
                    .mMeshDistance = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferDistanceTarget ),
                };

                for ( u32 sun{}; sun < kSunLayers && HasSun( sun ); ++sun ) {
                    frame.mSuns[frame.mCount++] = Sun{
                        .mToLight = shadows.mDirectionalToLight[sun],
                        .mTangent = shadows.mDirectionalTangents[sun],
                        .mOutput = context.GetUAV( info.mSuns[sun].mVisibility ),
                    };
                }

                context.UploadValue( info.mRayFrame, 0, frame );
            } ) );

        rays.RegisterSunShadowPass( graph, info, mSize, [this] { return HasSun( 0 ); } );
    }

    // From the maps. With rays only while there is nothing to trace yet.
    auto SunShadowModule::RegisterEvaluation( FrameGraph &graph, const u32 sun ) -> void {
        const auto &images{ graph.GetData<SunShadowInfo>().mSuns[sun] };
        auto task{ FGTask::Compute( string::Format( "SunShadow_Evaluate_{}", sun ), kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget )
            .ReadsWrites( images.mVisibility );
        ReadShadowMaps( task, graph.GetData<ShadowMapInfo>() );

        graph.AddTask( task.RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

                if ( shadows.mDirectionalRecords[sun] >= shadows.mRecordCount || ( mRays && mRays->IsTracing() ) ) {
                    return;
                }

                // Matches Parameters in SunShadowEvaluate_Comp.slang.
                struct Parameters {
                    u64 mCamera{};
                    u64 mRecords{};
                    u32 mRecord{};
                    u32 mDepth{};
                    u32 mOutput{};
                    u32 mMeshDistance{};
                    float3 mToLight{};
                };

                context.Bind( mEvaluatePipeline );
                context.SetParameters( Parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mRecords = context.GetAddress( shadows.mRecordsBuffer ),
                    .mRecord = shadows.mDirectionalRecords[sun],
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( blackboard.Get<SunShadowInfo>().mSuns[sun].mVisibility ),
                    .mMeshDistance = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferDistanceTarget ),
                    .mToLight = shadows.mDirectionalToLight[sun],
                } );
                context.DispatchThreads( mSize, kGroupSide );
            } ) );
    }

    auto SunShadowModule::RegisterAccumulation( FrameGraph &graph, const u32 sun ) -> void {
        const auto &images{ graph.GetData<SunShadowInfo>().mSuns[sun] };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto frame{ graph.GetData<TemporalModuleInfo>().mFrame };

        auto task{ FGTask::Compute( string::Format( "SunShadow_Accumulate_{}", sun ), kPassGroup ) };
        task.Reads( frame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( prepass.mGBufferDistanceTarget )
            .Reads( scene.mIndexBuffer )
            .Reads( scene.mPreviousTransformBuffer )
            .Reads( images.mVisibility )
            .Reads( images.mHistory )
            .Writes( images.mAccumulated );

        if ( prepass.mVisibilityBufferEnabled ) {
            task.Reads( prepass.mVisibilityTarget );
        }

        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );

        graph.AddTask( task.RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun, frame]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &images{ blackboard.Get<SunShadowInfo>().mSuns[sun] };
                const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };

                // Matches Parameters in SunShadowAccumulate_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u32 mTraced{};
                    u32 mHistory{};
                    u32 mDepth{};
                    u32 mMeshDistance{};
                    u32 mVisibility{};
                    u32 mHasVisibility{};
                    u32 mOutput{};
                    u32 mHasHistory{};
                };

                context.Bind( mAccumulatePipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( frame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mTraced = context.GetSRV( images.mVisibility ),
                    .mHistory = context.GetSRV( images.mHistory ),
                    .mDepth = context.GetSRV( prepass.mPrepassDepthTarget ),
                    .mMeshDistance = context.GetSRV( prepass.mGBufferDistanceTarget ),
                    .mVisibility = prepass.mVisibilityBufferEnabled ? context.GetSRV( prepass.mVisibilityTarget ) : 0u,
                    .mHasVisibility = prepass.mVisibilityBufferEnabled ? 1u : 0u,
                    .mOutput = context.GetUAV( images.mAccumulated ),
                    .mHasHistory = mHasHistory[sun] ? 1u : 0u,
                } );
                context.DispatchThreads( mSize, kGroupSide );
                mHasHistory[sun] = true;
            } ) );

        graph.AddTask( FGTask::Transfer( string::Format( "SunShadow_Keep_{}", sun ), kPassGroup )
            .CopySource( images.mAccumulated )
            .CopyDestination( images.mHistory )
            .KeepAlive()
            .RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun]( TransferContext &context, Blackboard &blackboard ) {
                const auto &images{ blackboard.Get<SunShadowInfo>().mSuns[sun] };
                const rhi::TextureSlice slice{
                    .mWidth = mSize.x,
                    .mHeight = mSize.y,
                    .mDepth = 1,
                };
                context.CopyTexture( images.mAccumulated, slice, images.mHistory, slice );
            } ) );
    }

    auto SunShadowModule::RegisterFinish( FrameGraph &graph, const u32 sun ) -> void {
        const auto &images{ graph.GetData<SunShadowInfo>().mSuns[sun] };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };
        const auto source{ mRays ? images.mAccumulated : images.mVisibility };
        const bool hasGrass{ shadows.mGrassLayers[sun].mHandle != 0 };

        auto task{ FGTask::Compute( string::Format( "SunShadow_Finish_{}", sun ), kPassGroup ) };
        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( source )
            .Writes( shadows.mSunLayers[sun] );

        if ( hasGrass ) {
            const auto &grass{ graph.GetData<GrassModuleInfo>() };
            task.Reads( grass.mGrassContactDepth )
                .Reads( grass.mGrassContactMask )
                .Writes( shadows.mGrassLayers[sun] );
        }

        graph.AddTask( task.RunsWhen( [this, sun] { return HasSun( sun ); } )
            .Executes( [this, sun, source, hasGrass]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };

                const auto *grass{ hasGrass ? &blackboard.Get<GrassModuleInfo>() : nullptr };
                const bool hasBlades{ grass && grass->mModule->HasContactShadows() };

                // Matches Parameters in SunShadowFinish_Comp.slang.
                struct Parameters {
                    u64 mCamera{};
                    u32 mVisibility{};
                    u32 mDepth{};
                    u32 mOutput{};
                    u32 mGrassDepth{ kNoGrass };
                    u32 mGrassCoverage{};
                    u32 mGrassOutput{};
                    u32 mFlags{};
                    u32 mNoise{};
                    float3 mToLight{};
                    f32 mContactLength{};
                };

                context.Bind( mFinishPipeline );
                context.SetParameters( Parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mVisibility = context.GetSRV( source ),
                    .mDepth = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mOutput = context.GetUAV( shadows.mSunLayers[sun] ),
                    .mGrassDepth = hasBlades ? context.GetSRV( grass->mGrassContactDepth ) : kNoGrass,
                    .mGrassCoverage = hasBlades ? context.GetSRV( grass->mGrassContactMask ) : 0u,
                    .mGrassOutput = hasGrass && HasGround() ? context.GetUAV( shadows.mGrassLayers[sun] ) : kNoGrass,
                    .mFlags = mIsSoft || mRays ? kSmoothBit : 0u,
                    .mNoise = mIsAveraged ? mFrame : 0u,
                    .mToLight = shadows.mDirectionalToLight[sun],
                    .mContactLength = mContactLength,
                } );
                context.DispatchThreads( mSize, kGroupSide );
                mFrame += sun == 0 ? 1u : 0u;
            } ) );
    }

}// namespace mikoto::graphics
