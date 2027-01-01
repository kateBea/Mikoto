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

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include <glm/glm.hpp>

#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/GeometryScene.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ProbeVolumes.hh>
#include <Graphics/Modules/Lighting/ReflectionProbeWorld.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // Light of the sky
    // =================================================

    // Cells of the smallest box, in metres, and how much larger those of the next are: the boxes are 16, 48,
    // 144 and 432 metres wide.
    static constexpr f32 kSmallestCell{ 0.5f };
    static constexpr f32 kCascadeScale{ 3.0f };

    static_assert( sizeof( AmbientCascade ) == 64 );
    static_assert( sizeof( ProbeVolumeRecord ) == 128 );
    static_assert( sizeof( SkyShelter ) == 80 );
    static_assert( sizeof( AmbientLightFrame ) == kAmbientCascadeCount * sizeof( AmbientCascade ) + 48 );

    auto ReadAmbientLight( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        const auto *info{ graph.TryGetData<AmbientLightInfo>() };

        if ( !info ) {
            return task;
        }

        task.Reads( info->mFrame ).Reads( info->mVolumes ).Reads( info->mShelters );

        for ( const auto texture: info->mTextures ) {
            if ( texture.mHandle ) {
                task.Reads( texture );
            }
        }

        return task;
    }

    auto AmbientLightModule::Prepare( const scene::World *world, const scene::Camera *camera ) -> void {
        mWorld = world;
        mCamera = camera;
    }

    auto AmbientLightModule::RegisterResources( FrameGraph &graph, const bool isLive ) -> void {
        MKT_BEGIN_PROFILER();

        mIsLive = isLive;
        mFrame = {};

        auto &info{ graph.GetOrCreate<AmbientLightInfo>() };
        info = AmbientLightInfo{ .mModule = this };

        const auto buffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        } };

        info.mFrame = buffer( "AmbientLight_Frame", sizeof( AmbientLightFrame ) );
        info.mVolumes = buffer( "AmbientLight_ProbeVolumes", sizeof( ProbeVolumeRecord ) );
        info.mShelters = buffer( "AmbientLight_Shelters", sizeof( SkyShelter ) );

        const auto sampler{ [&graph]( cstr name, const SamplerWrapMode wrap ) {
            return graph.Create( FGSamplerDescription{}
                .SetName( name )
                .SetFilter( SamplerFilter::eLinear )
                .SetWrap( wrap ) );
        } };

        mSampler = sampler( "AmbientLight_Sampler", SamplerWrapMode::eRepeat );
        mAtlasSampler = sampler( "AmbientLight_AtlasSampler", SamplerWrapMode::eClampToEdge );

        auto task{ FGTask::Transfer( "AmbientLight_Upload", kPassGroup ) };
        task.CopyDestination( info.mFrame ).CopyDestination( info.mVolumes ).CopyDestination( info.mShelters );

        if ( isLive ) {
            static constexpr eastl::array<cstr, kAmbientTextureCount> kNames{ "AmbientLight_Red", "AmbientLight_Green", "AmbientLight_Blue", "AmbientLight_Validity" };

            for ( usize index{}; index < info.mTextures.size(); ++index ) {
                const auto kind{ index % kAmbientTextureCount };
                info.mTextures[index] = graph.Create( FGTextureDescription{}
                    .SetName( kNames[kind] )
                    .SetWidth( kAmbientCells )
                    .SetHeight( kAmbientCells )
                    .SetDepth( kAmbientCells )
                    .SetDimensions( TextureDimension::eTexture3D )
                    .SetFormat( kind + 1 == kAmbientTextureCount ? Format::eRG16_FLOAT : Format::eRGBA16_FLOAT )
                    .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            }
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
            Upload( context, blackboard.Get<AmbientLightInfo>() );
        } ) );
    }

    auto AmbientLightModule::Upload( TransferContext &context, const AmbientLightInfo &info ) -> void {
        if ( mFilledWorld != mWorld ) {
            for ( auto &cascade: mFrame.mCascades ) {
                cascade.mIsFilled = 0;
            }

            mFilledWorld = mWorld;
        }

        mFrame.mCascadeCount = mIsLive && mCamera ? kAmbientCascadeCount : 0;
        mFrame.mSampler = context.GetSampler( mSampler );
        mFrame.mAtlasSampler = context.GetSampler( mAtlasSampler );

        if ( mFrame.mCascadeCount != 0 ) {
            f32 cellSize{ kSmallestCell };

            for ( usize index{}; index < mFrame.mCascades.size(); ++index ) {
                auto &cascade{ mFrame.mCascades[index] };
                cascade.mCellSize = cellSize;
                cellSize *= kCascadeScale;

                for ( u32 kind{}; kind < kAmbientTextureCount; ++kind ) {
                    const auto texture{ info.mTextures[index * kAmbientTextureCount + kind] };
                    cascade.mTextures[static_cast<i32>( kind )] = context.GetSRV( texture );
                    cascade.mImages[static_cast<i32>( kind )] = context.GetUAV( texture );
                }
            }

            MoveCascade( mCamera->GetPosition() );
        }

        UploadProbeVolumes( context, info );
        UploadShelters( context, info );
        context.UploadValue( info.mFrame, 0, mFrame );
    }

    // A box or ball in an actor's space, with half its size there; without a size it is everywhere.
    static auto MakeSkyShelter( const core::float4x4 &world, const core::float3 &halfSize, const f32 visibility ) -> eastl::optional<SkyShelter> {
        static constexpr f32 kSmallestVolume{ 1.0e-8f };

        const auto toWorld{ glm::scale( world, halfSize ) };
        const core::float3 halfExtents{ glm::length( core::float3{ toWorld[0] } ), glm::length( core::float3{ toWorld[1] } ), glm::length( core::float3{ toWorld[2] } ) };

        if ( halfExtents.x * halfExtents.y * halfExtents.z < kSmallestVolume ) {
            return eastl::nullopt;
        }

        // The columns of the transposed matrix are the rows.
        const auto toLocal{ glm::transpose( glm::inverse( toWorld ) ) };
        return SkyShelter{
            .mToLocal = { toLocal[0], toLocal[1], toLocal[2] },
            .mHalfExtents = halfExtents,
            .mVisibility = visibility,
        };
    }

    // The rooms of the world: post-process volumes and reflection probes that let less of the sky in.
    static auto FindSkyShelters( const scene::World &world ) -> eastl::vector<SkyShelter> {
        // A border this wide still has no visible step.
        static constexpr f32 kSmallestFade{ 0.01f };
        const auto &registry{ world.GetRegistry() };
        eastl::vector<SkyShelter> shelters{};

        for ( const auto [entity, volume, transform, tag]: registry.view<scene::PostProcessVolumeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto &settings{ volume.GetSettings() };

            if ( !tag.IsActive() || !settings.mEnabled || settings.mSkyVisibility >= 1.0f ) {
                continue;
            }

            const auto visibility{ glm::mix( 1.0f, settings.mSkyVisibility, settings.mBlendWeight ) };

            if ( settings.mUnbound ) {
                shelters.push_back( SkyShelter{ .mFade = kSmallestFade, .mVisibility = visibility } );
            } else if ( auto shelter{ MakeSkyShelter( transform.GetWorldTransform(), settings.mHalfExtent, visibility ) } ) {
                shelter->mReach = settings.mBlendDistance;
                shelter->mFade = glm::max( settings.mBlendDistance, kSmallestFade );
                shelters.push_back( *shelter );
            }
        }

        for ( const auto [entity, probe, transform, tag]: registry.view<scene::ReflectionProbeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() || probe.mSkyVisibility >= 1.0f ) {
                continue;
            }

            const bool isBall{ probe.mShape == scene::ReflectionProbeShape::eSphere };
            const auto halfSize{ isBall ? core::float3{ probe.mInfluenceRadius } : probe.mInfluenceSize * 0.5f };

            if ( auto shelter{ MakeSkyShelter( transform.GetWorldTransform(), halfSize, probe.mSkyVisibility ) } ) {
                shelter->mFade = glm::max( probe.mBlendDistance, kSmallestFade );
                shelter->mIsBall = isBall ? 1u : 0u;
                shelters.push_back( *shelter );
            }
        }

        return shelters;
    }

    auto AmbientLightModule::UploadShelters( TransferContext &context, const AmbientLightInfo &info ) -> void {
        const auto shelters{ mWorld ? FindSkyShelters( *mWorld ) : eastl::vector<SkyShelter>{} };
        mFrame.mShelterCount = static_cast<u32>( shelters.size() );

        if ( !shelters.empty() ) {
            ( void )context.EnsureBufferCapacity( info.mShelters, shelters.size() * sizeof( SkyShelter ) );
            context.UploadArray( info.mShelters, 0, shelters );
        }

        mFrame.mShelters = context.GetAddress( info.mShelters );
    }

    auto AmbientLightModule::UploadProbeVolumes( TransferContext &context, const AmbientLightInfo &info ) -> void {
        eastl::vector<ProbeVolumeRecord> records{};

        for ( const auto &volume: mWorld ? GetProbeVolumes( *mWorld ) : eastl::vector<PlacedProbeVolume>{} ) {
            const auto &textures{ volume.mTextures };
            records.push_back( ProbeVolumeRecord{
                .mShape = volume.mShape,
                .mColors = { context.GetExternalSRV( textures.mColors[0] ), context.GetExternalSRV( textures.mColors[1] ),
                    context.GetExternalSRV( textures.mColors[2] ), context.GetExternalSRV( textures.mSky ) },
                .mValidity = context.GetExternalSRV( textures.mValidity ),
                .mIndex = context.GetExternalSRV( textures.mIndex ),
            } );
        }

        mFrame.mProbeVolumeCount = static_cast<u32>( records.size() );

        if ( !records.empty() ) {
            ( void )context.EnsureBufferCapacity( info.mVolumes, records.size() * sizeof( ProbeVolumeRecord ) );
            context.UploadArray( info.mVolumes, 0, records );
        }

        mFrame.mProbeVolumes = context.GetAddress( info.mVolumes );
    }

    // One box a frame: the nearest every other time, the rest in turn. A box moves only when it is filled, so
    // that shading never looks into cells that hold another place's light.
    auto AmbientLightModule::MoveCascade( const float3 eye ) -> void {
        // A frame without rays left its box in a new place with the old light.
        if ( mIsUpdateMissing ) {
            mFrame.mCascades[mFrame.mUpdatedCascade].mIsFilled = 0;
        }

        mIsUpdateMissing = true;
        const u32 turn{ mFrame.mFrameIndex++ };
        mFrame.mUpdatedCascade = turn % 2 == 0 ? 0 : 1 + turn / 2 % ( kAmbientCascadeCount - 1 );

        auto &cascade{ mFrame.mCascades[mFrame.mUpdatedCascade] };
        cascade.mPreviousOrigin = cascade.mOrigin;
        cascade.mOrigin = glm::ivec3{ glm::floor( eye / cascade.mCellSize ) } - glm::ivec3{ static_cast<i32>( kAmbientCells / 2 ) };
    }

    auto AmbientLightModule::FinishUpdate() -> void {
        mFrame.mCascades[mFrame.mUpdatedCascade].mIsFilled = 1;
        mIsUpdateMissing = false;
    }

    auto AmbientLightModule::HasUpdate() const -> bool {
        return mFrame.mCascadeCount != 0;
    }

    // =================================================
    // Reflection probes
    // =================================================

    // A sphere's volume is 4/3 pi r^3; a box's is the product of its full extents.
    static constexpr core::f32 kSphereVolumeFactor{ 4.0f / 3.0f * std::numbers::pi_v<core::f32> };
    static constexpr core::f32 kBoxVolumeFactor{ 8.0f };

    // One bit per probe, and the culling's thread group ( ReflectionProbeCulling_Comp ).
    static constexpr core::usize kClusterMaskBytes{ kMaxReflectionProbes / 8 };
    static constexpr core::u32 kCullingGroupSize{ 64 };

    // The mirror ball at a selected probe's capture point, in metres.
    static constexpr core::f32 kMirrorBallRadius{ 0.25f };

    // A probe frame: the actor's rotation ( its scale removed ) and position. Rows map world to local.
    struct ProbeFrame {
        core::float4 mRows[3]{};
        core::float3 mScale{};
    };

    static auto MakeProbeFrame( const core::float4x4 &world ) -> ProbeFrame {
        ProbeFrame frame{};
        const core::float3 position{ world[3] };

        for ( core::u32 axis{}; axis < 3; ++axis ) {
            const core::float3 column{ world[axis] };
            frame.mScale[axis] = glm::length( column );

            const auto direction{ frame.mScale[axis] > 0.0f ? column / frame.mScale[axis] : core::float3{} };
            frame.mRows[axis] = core::float4{ direction, -glm::dot( direction, position ) };
        }

        return frame;
    }

    auto ReadReflectionProbes( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *probes{ graph.TryGetData<ReflectionProbeModuleInfo>() } ) {
            task.Reads( probes->mFrame ).Reads( probes->mRecords ).Reads( probes->mClusters );
        }

        return task;
    }

    ReflectionProbeModule::ReflectionProbeModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {}

    static auto GetReflectionProbeDebugView( FinalImageType type ) -> ReflectionProbeDebugView {
        switch ( type ) {
            case FinalImageType::eReflectionProbes: return ReflectionProbeDebugView::eReflections;
            case FinalImageType::eReflectionProbeCoverage: return ReflectionProbeDebugView::eCoverage;
            default: return ReflectionProbeDebugView::eNone;
        }
    }

    auto ReflectionProbeModule::Prepare( const ViewFrame &frame ) -> void {
        mScene = frame.mWorld;
        mDebugView = GetReflectionProbeDebugView( frame.mFinalImage );
        mBallProbe = 0;

        for ( const auto id: frame.mSettings.mView.mSelection ) {
            const auto *actor{ mScene ? mScene->FindByID( id ) : nullptr };

            if ( actor && actor->HasComponent<scene::ReflectionProbeComponent>() ) {
                mBallProbe = id;
                return;
            }
        }
    }

    auto ReflectionProbeModule::Gather( TransferContext &ctx ) -> void {
        MKT_BEGIN_PROFILER();

        mGathered.clear();
        mRecords.clear();
        mBall.reset();

        auto *cubes{ mScene ? mScene->GetRenderState()->FindReflectionProbes() : nullptr };

        if ( !cubes ) {
            return;
        }

        const auto &registry{ mScene->GetRegistry() };

        for ( auto [entity, probe, transform, tag]: registry.view<scene::ReflectionProbeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto cube{ cubes->FindCube( static_cast<core::u64>( tag.GetGuid() ) ) };

            if ( !cube ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            const auto frame{ MakeProbeFrame( world ) };
            const auto largest{ std::max( frame.mScale.x, std::max( frame.mScale.y, frame.mScale.z ) ) };
            const bool sphere{ probe.mShape == scene::ReflectionProbeShape::eSphere };

            ReflectionProbeRecord record{
                .mInfluenceExtents = core::float4{ 0.5f * probe.mInfluenceSize * frame.mScale, probe.mInfluenceRadius * largest },
                .mProxyExtents = core::float4{ 0.5f * probe.mProxySize * frame.mScale, probe.mProxyRadius * largest },
                .mCapture = core::float4{ core::float3{ world * core::float4{ probe.mCaptureOffset, 1.0f } }, probe.mIntensity },
                .mCube = ctx.GetExternalSRV( cube ),
                .mMipCount = cube->GetMipLevelCount(),
                .mFlags = ( sphere ? kReflectionProbeSphereBit : 0u ) | ( probe.mBoxProjection ? kReflectionProbeBoxProjectionBit : 0u ),
                .mBlendDistance = probe.mBlendDistance,
            };

            // Proxy and influence share the actor's frame; only their sizes differ.
            for ( core::u32 row{}; row < 3; ++row ) {
                record.mInfluenceRows[row] = frame.mRows[row];
                record.mProxyRows[row] = frame.mRows[row];
            }

            if ( static_cast<core::u64>( tag.GetGuid() ) == mBallProbe ) {
                mBall = MirrorBall{ .mCenter = core::float3{ record.mCapture }, .mCube = record.mCube };
            }

            const auto extents{ core::float3{ record.mInfluenceExtents } };
            const auto radius{ record.mInfluenceExtents.w };

            mGathered.push_back( Gathered{
                .mRecord = record,
                .mPriority = probe.mPriority,
                .mVolume = sphere ? kSphereVolumeFactor * radius * radius * radius : kBoxVolumeFactor * extents.x * extents.y * extents.z,
            } );
        }

        // Higher priority first; among equals the smaller volume, the more local probe.
        eastl::sort( mGathered.begin(), mGathered.end(), []( const Gathered &left, const Gathered &right ) {
            return left.mPriority != right.mPriority ? left.mPriority > right.mPriority : left.mVolume < right.mVolume;
        } );

        const auto count{ std::min( static_cast<core::u32>( mGathered.size() ), kMaxReflectionProbes ) };
        mRecords.reserve( count );

        for ( core::u32 index{}; index < count; ++index ) {
            mRecords.push_back( mGathered[index].mRecord );
        }
    }

    auto ReflectionProbeModule::RegisterResources( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<ReflectionProbeModuleInfo>() };
        const auto buffer = [&]( const char *name, core::usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        };

        info.mFrame = buffer( "ReflectionProbe_Frame", sizeof( ReflectionProbeFrame ) );
        info.mRecords = buffer( "ReflectionProbe_Records", sizeof( ReflectionProbeRecord ) );
        info.mClusters = buffer( "ReflectionProbe_Clusters", kClusterMaskBytes );

        graph.AddTask( FGTask::Transfer( "ReflectionProbe_Upload", kPassGroup )
            .CopyDestination( info.mFrame )
            .CopyDestination( info.mRecords )
            .CopyDestination( info.mClusters )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) -> void {
                const auto &data{ b.Get<ReflectionProbeModuleInfo>() };
                Gather( ctx );

                if ( !mRecords.empty() ) {
                    ( void )ctx.EnsureBufferCapacity( data.mRecords, mRecords.size() * sizeof( ReflectionProbeRecord ) );
                    ctx.UploadArray( data.mRecords, 0, mRecords );
                }

                const auto *prepass{ b.TryGet<PrepassModuleInfo>() };
                const auto grid{ prepass ? prepass->mClusterGrid : core::uint4{} };
                ( void )ctx.EnsureBufferCapacity( data.mClusters, std::max( grid.w, 1u ) * kClusterMaskBytes );

                ctx.UploadValue( data.mFrame, 0, ReflectionProbeFrame{
                    .mGrid = grid,
                    .mRecords = ctx.GetAddress( data.mRecords ),
                    .mClusters = ctx.GetAddress( data.mClusters ),
                    .mCount = static_cast<core::u32>( mRecords.size() ),
                } );
            } ) );
    }

    auto ReflectionProbeModule::RegisterCulling( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto pipeline{ graph.CreateCompute( "ReflectionProbe_Culling", "ReflectionProbeCulling_Comp.slang" ) };
        const auto &probes{ graph.GetData<ReflectionProbeModuleInfo>() };

        graph.AddTask( FGTask::Compute( "ReflectionProbe_Culling", kPassGroup )
            .Writes( probes.mClusters )
            .Reads( probes.mFrame )
            .Reads( probes.mRecords )
            .Reads( graph.GetData<PrepassModuleInfo>().mClusterBounds )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .RunsWhen( [this] { return mScene && mScene->HasAny<scene::ReflectionProbeComponent>(); } )
            .Executes( [this, pipeline]( ComputeContext &ctx, core::Blackboard &b ) -> void {
                const auto &prepass{ b.Get<PrepassModuleInfo>() };

                if ( mRecords.empty() || prepass.mClusterGrid.w == 0 ) {
                    return;
                }

                // Matches CullingParams in ReflectionProbeCulling_Comp.slang.
                struct CullingParams {
                    core::u64 mBounds{};
                    core::u64 mCamera{};
                    core::u64 mFrame{};
                } params{
                    .mBounds = ctx.GetAddress( prepass.mClusterBounds ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mFrame = ctx.GetAddress( b.Get<ReflectionProbeModuleInfo>().mFrame ),
                };
                ctx.SetParameters( params );
                ctx.Bind( pipeline );
                ctx.DispatchThreads( prepass.mClusterGrid.w, kCullingGroupSize );
            } ) );
    }

    auto ReflectionProbeModule::RegisterDebugOverlay( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ReflectionProbe_Debug" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ReflectionProbeDebug_Frag.slang", FGStageType::ePixel ) ) };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };

        auto task{ FGTask::Raster( "ReflectionProbe_Debug", kPassGroup )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( prepass.mGBufferNormalTarget )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData ) };
        ReadReflectionProbes( task, graph );

        graph.AddTask( task.ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return mDebugView != ReflectionProbeDebugView::eNone || mBallProbe != 0; } )
            .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) -> void {
                if ( mDebugView == ReflectionProbeDebugView::eNone && !mBall ) {
                    return;
                }

                // Matches DebugParams in ReflectionProbeDebug_Frag.slang.
                struct DebugParams {
                    core::float4 mBall{};
                    core::u64 mCamera{};
                    core::u32 mDepth{};
                    core::u32 mNormals{};
                    core::u32 mSampler{};
                    core::u32 mMode{};
                    core::u32 mBallCube{};
                } params{
                    .mBall = mBall ? core::float4{ mBall->mCenter, kMirrorBallRadius } : core::float4{},
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mNormals = ctx.GetSRV( b.Get<PrepassModuleInfo>().mGBufferNormalTarget ),
                    .mSampler = ctx.GetSampler( b.Get<GeometrySceneInfo>().mBasicSampler ),
                    .mMode = static_cast<core::u32>( mDebugView ),
                    .mBallCube = mBall ? mBall->mCube : 0u,
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( static_cast<core::f32>( width ), static_cast<core::f32>( height ) ) ) );
                ctx.Bind( pipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }

    // =================================================
    // Light from the picture itself
    // =================================================

    // Stachowiak / Uludag: normalized BRDF/PDF ray reuse and reflection-depth reprojection.
    // https://advances.realtimerendering.com/s2015/Stochastic%20Screen-Space%20Reflections.pptx
    // Useful open implementations of the traversal/reconstruction stages:
    // https://github.com/GPUOpen-Effects/FidelityFX-SSSR
    // https://github.com/turanszkij/WickedEngine/tree/master/WickedEngine/shaders

    namespace {

        constexpr core::u32 kMaxReflectionMips{ 16 };

        struct ReflectionFrameData {
            core::float4x4 mInverseView{ 1.0f };
            core::float4x4 mPreviousViewProjection{ 1.0f };
            core::float4x4 mPreviousView{ 1.0f };
            core::float4 mScreen{};
            core::float4 mTrace{};
            core::float4 mFilter{};
            glm::uvec4 mControl{};
        };

    }// namespace

    IndirectLightingModule::IndirectLightingModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto IndirectLightingModule::SetSettings( const ScreenSpaceReflectionSettings& settings ) -> void {
        if ( settings != mSettings ) {
            ResetHistory();
            mSettings = settings;
        }
    }

    auto IndirectLightingModule::ResetHistory() -> void {
        mReflectionHistoryValid = false;
        mFrameIndex = 0;
    }

    auto IndirectLightingModule::Prepare( const ViewFrame &frame, const TemporalModule &temporal ) -> void {
        const auto *scene{ frame.mWorld };
        const auto *camera{ frame.mCamera };
        const bool rayTracedReflections{ frame.mKey.mTracesRays && frame.mSettings.mRayTracing.mReflectionsEnabled };

        SetSettings( frame.mSettings.mScreenSpaceReflections );
        mCamera = camera;
        mFilmShift = temporal.GetFilmShiftMatrix();

        mCanRenderReflections = scene && camera && mSettings.mEnabled && !rayTracedReflections;

        if ( !mCanRenderReflections ) {
            ResetHistory();
            return;
        }

        float projectionDifference{};
        const auto& projection{ camera->GetProjection() };
        for ( core::u32 column{}; column < 4; ++column ) {
            for ( core::u32 row{}; row < 4; ++row ) {
                projectionDifference = std::max( projectionDifference, std::abs( projection[column][row] - mPreviousProjection[column][row] ) );
            }
        }

        const auto inverseView{ glm::inverse( camera->GetViewMatrix() ) };
        const auto inversePreviousView{ glm::inverse( mPreviousView ) };
        const float facing{ glm::dot( core::float3{ inverseView[2] }, core::float3{ inversePreviousView[2] } ) };
        if ( scene != mHistoryScene || camera != mHistoryCamera || projectionDifference > 0.001f ||
             glm::length( camera->GetPosition() - mPreviousCameraPosition ) > 5.0f || facing < 0.5f ) {
            ResetHistory();
        }

        mHistoryScene = scene;
        mHistoryCamera = camera;
    }

    auto IndirectLightingModule::RegisterSurfaceTargets( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        auto& info{ graph.GetOrCreate<IndirectLightingModuleInfo>() };
        // Deferred lighting writes these from a compute shader ( GeometryShadingModule::RegisterDeferredLighting ).
        const bool isDeferred{ IsDeferred( graph ) };
        const auto target{ [&]( core::cstr name, rhi::Format format, rhi::Multisampling count ) {
            rhi::TextureUsageFlags usage{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource |
                                          rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::CopyDest };

            if ( isDeferred && count == rhi::Multisampling::eMsaaX1 ) {
                usage = usage | rhi::TextureUsageFlagsBits::UnorderedAccess;
            }

            return graph.Create( FGTextureDescription{}
                .SetName( name ).SetWidth( width ).SetHeight( height )
                .SetFormat( format ).SetMultisampling( count )
                .SetUsage( usage ) );
        } };

        info.mSurfaceResponse = target( "SSR_SurfaceResponse", rhi::Format::eRGBA16_FLOAT, rhi::Multisampling::eMsaaX1 );
        info.mEnvironmentSpecular = target( "SSR_EnvironmentSpecular", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat, rhi::Multisampling::eMsaaX1 );
        info.mRasterSurfaceResponse = info.mSurfaceResponse;
        info.mRasterEnvironmentSpecular = info.mEnvironmentSpecular;

        if ( samples != rhi::Multisampling::eMsaaX1 ) {
            info.mRasterSurfaceResponse = target( "SSR_SurfaceResponse_MSAA", rhi::Format::eRGBA16_FLOAT, samples );
            info.mRasterEnvironmentSpecular = target( "SSR_EnvironmentSpecular_MSAA", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat, samples );
        }
    }

    auto IndirectLightingModule::RegisterPasses( FrameGraph& graph, rhi::Multisampling samples ) -> void {
        MKT_BEGIN_PROFILER();

        const auto [renderWidth, renderHeight]{ rhi::InferDimensions( mResolution ) };
        const core::u32 width{ core::as<core::u32>( renderWidth ) };
        const core::u32 height{ core::as<core::u32>( renderHeight ) };
        const core::u32 traceWidth{ mSettings.mHalfResolution ? ( width + 1 ) / 2 : width };
        const core::u32 traceHeight{ mSettings.mHalfResolution ? ( height + 1 ) / 2 : height };
        const auto surface{ graph.GetData<IndirectLightingModuleInfo>() };
        const auto distance{ graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget };
        const auto normal{ graph.GetData<PrepassModuleInfo>().mGBufferNormalTarget };
        const auto sceneColor{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        const auto light{ graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat };
        const auto description{ []( core::cstr name, core::u32 x, core::u32 y, rhi::Format format ) {
            return FGTextureDescription{}
                .SetName( name )
                .SetWidth( x )
                .SetHeight( y )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess |
                           rhi::TextureUsageFlagsBits::CopySource | rhi::TextureUsageFlagsBits::CopyDest );
        } };

        // Pyramids, trace results and the composite are rebuilt every frame and
        // alias other per-frame memory; only the temporal pair persists.
        const auto texture{ [&]( core::cstr name, core::u32 x, core::u32 y, rhi::Format format ) {
            return graph.CreateTransient( description( name, x, y, format ) );
        } };
        const auto persistentTexture{ [&]( core::cstr name, core::u32 x, core::u32 y, rhi::Format format ) {
            return graph.Create( description( name, x, y, format ) );
        } };
        const auto pipeline{ [&]( core::cstr name, core::cstr shader ) {
            return graph.CreateCompute( name, shader );
        } };
        const auto dispatch{ []( ComputeContext& ctx, FGPipelineHandle pipeline, const auto& parameters,
            core::u32 x, core::u32 y ) {
            ctx.Bind( pipeline );
            ctx.SetParameters( parameters );
            ctx.DispatchThreads( core::uint2{ x, y }, 8 );
        } };

        const auto frameBuffer{ graph.Create( FGBufferDescription{}
            .SetName( "SSR_FrameData" ).SetSizeBytes( MKT_SIZEOF( ReflectionFrameData ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) ) };
        const auto sampler{ graph.Create( FGSamplerDescription{}.SetName( "SSR_LinearClamp" )
            .SetFilter( rhi::SamplerFilter::eLinear ).SetWrap( rhi::SamplerWrapMode::eClampToEdge ) ) };

        graph.AddTask( FGTask::Transfer( "SSR_Upload", kPassGroup )
            .CopyDestination( frameBuffer )
            .RunsWhen( [this] { return mCanRenderReflections; } )
            .Executes( [=, this]( TransferContext& ctx, core::Blackboard& ) {
                const auto& projection{ mCamera->GetProjection() };
                const auto nearClip{ projection * core::float4{ 0, 0, -mCamera->GetNearPlane(), 1 } };
                const auto farClip{ projection * core::float4{ 0, 0, -mCamera->GetFarPlane(), 1 } };
                ReflectionFrameData frame{};
                frame.mInverseView = glm::inverse( mCamera->GetViewMatrix() );
                frame.mPreviousViewProjection = mPreviousViewProjection;
                frame.mPreviousView = mPreviousView;
                frame.mScreen = { core::as<core::f32>( width ), core::as<core::f32>( height ),
                    core::as<core::f32>( traceWidth ), core::as<core::f32>( traceHeight ) };
                frame.mTrace = { mSettings.mMaxDistance, mSettings.mThickness, mSettings.mMaxRoughness, mSettings.mSamplingBias };
                frame.mFilter = { mSettings.mHistoryWeight, core::as<core::f32>( mSettings.mSpatialSamples ), mSettings.mIntensity, 0 };
                frame.mControl = { mFrameIndex, mReflectionHistoryValid ? 1u : 0u,
                    nearClip.z / nearClip.w > farClip.z / farClip.w ? 1u : 0u, mSettings.mMaxSteps };
                ctx.UploadValue( frameBuffer, 0, frame );
            } ) );

        if ( samples != rhi::Multisampling::eMsaaX1 ) {
            {
                auto task{ FGTask::Transfer( "SSR_ResolveSurface", kPassGroup ) };

                for ( auto input: { surface.mRasterSurfaceResponse, surface.mRasterEnvironmentSpecular } ) {
                    task.Reads( FGPipelineStage::eResolve, input );
                }

                for ( auto output: { surface.mSurfaceResponse, surface.mEnvironmentSpecular } ) {
                    task.Writes( FGPipelineStage::eResolve, output );
                }

                graph.AddTask( task.Executes( [=]( TransferContext& ctx, core::Blackboard& ) {
                    ctx.Resolve( surface.mRasterSurfaceResponse, surface.mSurfaceResponse );
                    ctx.Resolve( surface.mRasterEnvironmentSpecular, surface.mEnvironmentSpecular );
                } ) );
            }
        }

        std::array<FGTextureHandle, kMaxReflectionMips> depths{};
        std::array<FGTextureHandle, kMaxReflectionMips> colors{};
        core::u32 mipCount{};
        core::u32 mipWidth{ width };
        core::u32 mipHeight{ height };
        const auto depthPipeline{ pipeline( "SSR_DepthHierarchy", "SSR_Depth_Comp.slang" ) };
        const auto colorPipeline{ pipeline( "SSR_ColorPyramid", "SSR_Color_Comp.slang" ) };
        const auto reduce{ [&, this]( core::cstr name, FGTextureHandle input, FGTextureHandle output,
            core::u32 x, core::u32 y, core::u32 mode, FGPipelineHandle shader ) {
            graph.AddTask( FGTask::Compute( name, kPassGroup )
                .Reads( input )
                .Writes( output )
                .Reads( frameBuffer )
                .Reads( camera )
                .RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                    struct Parameters {
                        SPointer mFrame;
                        SPointer mCamera;
                        core::u32 mInput;
                        core::u32 mOutput;
                        core::u32 mWidth;
                        core::u32 mHeight;
                        core::u32 mMode;
                    } parameters{
                        .mFrame = ctx.GetAddress( frameBuffer ),
                        .mCamera = ctx.GetAddress( camera ),
                        .mInput = ctx.GetSRV( input ),
                        .mOutput = ctx.GetUAV( output ),
                        .mWidth = x,
                        .mHeight = y,
                        .mMode = mode,
                    };
                    dispatch( ctx, shader, parameters, x, y );
                } ) );
        } };

        while ( mipCount < kMaxReflectionMips ) {
            const auto depthName{ string::Format( "SSR_Depth_{}", mipCount ) };
            depths[mipCount] = texture( depthName.c_str(), mipWidth, mipHeight, rhi::Format::eR32_FLOAT );
            reduce( depthName.c_str(), mipCount == 0 ? distance : depths[mipCount - 1],
                depths[mipCount], mipWidth, mipHeight, mipCount == 0 ? 0 : 1, depthPipeline );

            if ( mipCount == 0 ) {
                colors[0] = sceneColor;
            }
            else {
                const auto colorName{ string::Format( "SSR_Color_{}", mipCount ) };
                colors[mipCount] = texture( colorName.c_str(), mipWidth, mipHeight, light );
                reduce( colorName.c_str(), colors[mipCount - 1], colors[mipCount], mipWidth, mipHeight, 2, colorPipeline );
            }
            ++mipCount;
            if ( mipWidth == 1 && mipHeight == 1 ) {
                break;
            }
            mipWidth = std::max( 1u, ( mipWidth + 1 ) / 2 );
            mipHeight = std::max( 1u, ( mipHeight + 1 ) / 2 );
        }

        const auto hitPoints{ texture( "SSR_HitPoints", traceWidth, traceHeight, rhi::Format::eRGBA32_FLOAT ) };
        const auto directions{ texture( "SSR_DirectionPdf", traceWidth, traceHeight, rhi::Format::eRGBA32_FLOAT ) };
        const auto resolved{ texture( "SSR_SpatialResolve", width, height, light ) };
        const auto reflectionDistance{ texture( "SSR_ReflectionDistance", width, height, rhi::Format::eRGBA16_FLOAT ) };
        const auto filtered{ persistentTexture( "SSR_TemporalResolve", width, height, light ) };
        const auto metadata{ persistentTexture( "SSR_CurrentMetadata", width, height, rhi::Format::eRGBA32_FLOAT ) };
        const auto history{ persistentTexture( "SSR_ReflectionHistory", width, height, light ) };
        const auto historyMetadata{ persistentTexture( "SSR_MetadataHistory", width, height, rhi::Format::eRGBA32_FLOAT ) };
        const auto composite{ texture( "SSR_Composite", width, height, light ) };
        const auto tracePipeline{ pipeline( "SSR_Trace", "SSR_Trace_Comp.slang" ) };
        const auto resolvePipeline{ pipeline( "SSR_Resolve", "SSR_Resolve_Comp.slang" ) };
        const auto temporalPipeline{ pipeline( "SSR_Temporal", "SSR_Temporal_Comp.slang" ) };
        const auto compositePipeline{ pipeline( "SSR_Composite", "SSR_Composite_Comp.slang" ) };

        {
            auto task{ FGTask::Compute( "SSR_Trace", kPassGroup ) };

            task.Reads( frameBuffer )
                .Reads( camera );

            for ( auto input: { distance, normal, surface.mSurfaceResponse } ) {
                task.Reads( input );
            }

            for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                task.Reads( depths[mip] );
            }

            for ( auto output: { hitPoints, directions } ) {
                task.Writes( output );
            }

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    SPointer mCamera;
                    std::array<core::u32, kMaxReflectionMips> mDepthMips;
                    core::u32 mMipCount;
                    core::u32 mDistance;
                    core::u32 mNormal;
                    core::u32 mSurface;
                    core::u32 mHits;
                    core::u32 mDirections;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mDepthMips = {},
                    .mMipCount = mipCount,
                    .mDistance = ctx.GetSRV( distance ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mSurface = ctx.GetSRV( surface.mSurfaceResponse ),
                    .mHits = ctx.GetUAV( hitPoints ),
                    .mDirections = ctx.GetUAV( directions ),
                };
                for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                    parameters.mDepthMips[mip] = ctx.GetSRV( depths[mip] );
                }
                dispatch( ctx, tracePipeline, parameters, traceWidth, traceHeight );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "SSR_SpatialResolve", kPassGroup ) };

            task.Reads( frameBuffer )
                .Reads( camera );

            for ( auto input: { distance, normal, surface.mSurfaceResponse, hitPoints, directions } ) {
                task.Reads( input );
            }

            for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                task.Reads( colors[mip] );
            }

            for ( auto output: { resolved, reflectionDistance } ) {
                task.Writes( output );
            }

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    SPointer mCamera;
                    std::array<core::u32, kMaxReflectionMips> mColorMips;
                    core::u32 mMipCount;
                    core::u32 mDistance;
                    core::u32 mNormal;
                    core::u32 mSurface;
                    core::u32 mHits;
                    core::u32 mDirections;
                    core::u32 mOutput;
                    core::u32 mReflectionDistance;
                    core::u32 mSampler;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mColorMips = {},
                    .mMipCount = mipCount,
                    .mDistance = ctx.GetSRV( distance ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mSurface = ctx.GetSRV( surface.mSurfaceResponse ),
                    .mHits = ctx.GetSRV( hitPoints ),
                    .mDirections = ctx.GetSRV( directions ),
                    .mOutput = ctx.GetUAV( resolved ),
                    .mReflectionDistance = ctx.GetUAV( reflectionDistance ),
                    .mSampler = ctx.GetSampler( sampler ),
                };
                for ( core::u32 mip{}; mip < mipCount; ++mip ) {
                    parameters.mColorMips[mip] = ctx.GetSRV( colors[mip] );
                }
                dispatch( ctx, resolvePipeline, parameters, width, height );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "SSR_Temporal", kPassGroup ) };

            task.Reads( frameBuffer )
                .Reads( camera );

            for ( auto input: { resolved, reflectionDistance, distance, normal, surface.mSurfaceResponse, history, historyMetadata } ) {
                task.Reads( input );
            }

            for ( auto output: { filtered, metadata } ) {
                task.Writes( output );
            }

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    SPointer mCamera;
                    core::u32 mCurrent;
                    core::u32 mReflectionDistance;
                    core::u32 mDistance;
                    core::u32 mNormal;
                    core::u32 mSurface;
                    core::u32 mHistory;
                    core::u32 mHistoryMetadata;
                    core::u32 mOutput;
                    core::u32 mMetadataOutput;
                    core::u32 mSampler;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mCamera = ctx.GetAddress( camera ),
                    .mCurrent = ctx.GetSRV( resolved ),
                    .mReflectionDistance = ctx.GetSRV( reflectionDistance ),
                    .mDistance = ctx.GetSRV( distance ),
                    .mNormal = ctx.GetSRV( normal ),
                    .mSurface = ctx.GetSRV( surface.mSurfaceResponse ),
                    .mHistory = ctx.GetSRV( history ),
                    .mHistoryMetadata = ctx.GetSRV( historyMetadata ),
                    .mOutput = ctx.GetUAV( filtered ),
                    .mMetadataOutput = ctx.GetUAV( metadata ),
                    .mSampler = ctx.GetSampler( sampler ),
                };
                dispatch( ctx, temporalPipeline, parameters, width, height );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "SSR_Composite", kPassGroup ) };

            task.Reads( frameBuffer );

            for ( auto input: { sceneColor, filtered, surface.mEnvironmentSpecular } ) {
                task.Reads( input );
            }

            task.Writes( composite );

            graph.AddTask( task.RunsWhen( [this] { return mCanRenderReflections; } )
                .Executes( [=, this]( ComputeContext& ctx, core::Blackboard& ) {
                struct Parameters {
                    SPointer mFrame;
                    core::u32 mScene;
                    core::u32 mReflection;
                    core::u32 mEnvironment;
                    core::u32 mOutput;
                } parameters{
                    .mFrame = ctx.GetAddress( frameBuffer ),
                    .mScene = ctx.GetSRV( sceneColor ),
                    .mReflection = ctx.GetSRV( filtered ),
                    .mEnvironment = ctx.GetSRV( surface.mEnvironmentSpecular ),
                    .mOutput = ctx.GetUAV( composite ),
                };
                dispatch( ctx, compositePipeline, parameters, width, height );
            } ) );
        }

        // Ping-pong: the temporal result becomes next frame's history by exchanging
        // storage after SSR_Temporal, instead of copying two full-resolution images.
        graph.SwapTexturesAfterPass( "SSR_Temporal", filtered, history );
        graph.SwapTexturesAfterPass( "SSR_Temporal", metadata, historyMetadata );

        graph.AddTask( FGTask::Transfer( "SSR_Store", kPassGroup )
            .CopySource( composite )
            .CopyDestination( sceneColor )
            .RunsWhen( [this] { return mCanRenderReflections; } )
            .Executes( [=, this]( TransferContext& ctx, core::Blackboard& ) {
                // Copy back to the existing HDR handle so later glass, water and
                // post-process passes keep their established render-target bindings.
                const rhi::TextureSlice slice{
                    .mWidth = width,
                    .mHeight = height,
                    .mDepth = 1,
                };

                ctx.CopyTexture( composite, slice, sceneColor, slice );

                mPreviousView = mCamera->GetViewMatrix();
                mPreviousProjection = mCamera->GetProjection();
                mPreviousCameraPosition = mCamera->GetPosition();
                mPreviousViewProjection = mFilmShift * mPreviousProjection * mPreviousView;

                mReflectionHistoryValid = true;
                ++mFrameIndex;
            } ) );
    }

}// namespace mikoto::graphics
