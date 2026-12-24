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

#include <bit>
#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>

#include <Memory/Allocator.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/ForwardRenderer/WaterSpectrum.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Water/WaterWorld.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>

namespace mikoto::renderer {
    // https://www.bealto.com/gpu-fft.html
    // https://arm-software.github.io/opengl-es-sdk-for-android/ocean_f_f_t.html
    // https://3dmodelizm.ru/ext/graphics.ucsd.edu/courses/rendering/2005/jdewall/tessendorf.pdf
    // https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-18-using-vertex-texture-displacement

    using namespace mikoto::core;

    // The name of the ocean FFT's work in the world graph.
    static constexpr cstr kWaterWorldWork{ "Water" };

    static constexpr f32 kWaterGravity{ 9.81f };
    // Keep the appearance flags in sync with WaterScreenSpace_Helpers.slang.
    static constexpr u32 kWaterScreenReflections{ 128u };
    static constexpr u32 kWaterScreenRefraction{ 256u };
    static constexpr u32 kWaterAdaptiveGeometry{ 512u };
    static constexpr u32 kWaterCoastSide{ 512 };
    static constexpr u32 kWaterCoastMaximumSteps{ 7 };
    static constexpr f32 kWaterCoastMaximumStep{ .04f };
    static constexpr u32 kWaterMaximumInteractors{ 32 };
    static constexpr u32 kWaterDistantReflectionFilter{ 1024u };
    static constexpr u32 kWaterQuadtreeGeometry{ 2048u };
    static constexpr u32 kWaterSeaFoam{ 4096u };
    static constexpr u32 kWaterWaveCaustics{ 8192u };
    static constexpr u32 kWaterRiver{ 16384u };
    static constexpr u32 kWaterUnbounded{ 64u };

    // An infinite ocean's traced grid is this many points a side ( RayTracingWaterSurface_Comp ).
    static constexpr u32 kTracedOceanSide{ 513 };

    // Rivers: points from bank to bank, and how level another water must be with a river's end for the
    // two to join.
    static constexpr u32 kRiverColumns{ 17 };
    static constexpr f32 kRiverJoinHeight{ 1.0f };
    // The current is this much slower at the banks than in the middle.
    static constexpr f32 kRiverBankDrag{ .6f };
    static constexpr u32 kNoWaterRecord{ 0xffffffffu };
    // Where a river is that the camera isn't over: no lens is under it.
    static constexpr f32 kFarBelow{ -1e6f };
    // Room, in metres, for the lens around the camera's position.
    static constexpr f32 kWaterlineMargin{ .3f };

    // Quadtree water ( CDLOD, Strugar 2009, "Continuous Distance-Dependent Level of Detail for
    // Rendering Heightmaps" ): every drawn node is one instance of a patch of kWaterPatchQuads^2
    // quads. Keep in sync with base/Water_Helpers.slang.
    static constexpr u32 kWaterPatchQuads{ 16 };

    // The water body's depth the planar refraction's thin-volume approximation assumes below a plane
    // ( WaterPlane_Frag: path length = thickness / |cos| ): a material has no geometry thickness.
    static constexpr f32 kWaterRefractionThickness{ 8.0f };
    // GGX roughness below this loses its highlight to precision.
    static constexpr f32 kWaterMinimumRoughness{ 0.04f };
    static constexpr u32 kWaterPatchVertexCount{ kWaterPatchQuads * kWaterPatchQuads * 6 };
    static constexpr u32 kWaterMaxPatchesPerPlane{ 4096 };
    static constexpr u32 kWaterMaxPatchLevels{ 16 };
    // A level's range must exceed its node's diagonal by a margin, so neighbouring nodes differ
    // by one level at most and the morph closes every seam.
    static constexpr f32 kWaterMinimumRangeToNodeSize{ 2.5f };
    // Vertices start morphing toward the coarser grid at this fraction of their level's range.
    static constexpr f32 kWaterMorphStartRatio{ .7f };

    // Wakes: moving interactors drop Cauchy-Poisson point sources along their path
    // ( WaterWake_Comp ). Keep the record in sync with base/Water_Helpers.slang.
    static constexpr u32 kWaterMaxWakeSources{ 1024 };
    static constexpr f64 kWaterWakeLifetime{ 12.0 };       // Seconds a source keeps radiating.
    static constexpr f32 kWaterWakeMinimumSpeed{ .5f };    // m/s; slower motion leaves no wake.
    // Sources sit an eighth of the Kelvin wavelength 2 pi U^2 / g apart, so the sum over the
    // path stays smooth at every speed, within these bounds in metres.
    static constexpr f32 kWaterWakeSpacingRatio{ .125f };
    static constexpr f32 kWaterWakeMinimumSpacing{ .25f };
    static constexpr f32 kWaterWakeMaximumSpacing{ 4.0f };
    // Fraction of the swept volume pi R^2 ds that becomes the source's initial displacement.
    static constexpr f32 kWaterWakeVolumeScale{ .05f };
    // Sources farther than this from a plane's rest surface ( beyond their radius ) skip it.
    static constexpr f32 kWaterWakeSurfaceMargin{ 1.0f };

    // Matches WaterParameters in base/Water_Helpers.slang.
    struct WaterParameters {
        SPointer mVertices{};
        SPointer mIndices{};
        SPointer mCamera{};
        SPointer mSurfaces{};
        SPointer mWaves{};
        SPointer mLights{};

        core::u32 mSurface{};
        core::u32 mLightCount{};

        core::u32 mEnvironment{ 0xffffffffu };
        core::u32 mIrradiance{ 0xffffffffu };
        core::u32 mBrdf{ 0xffffffffu };
        core::u32 mSampler{};

        core::f32 mEnvironmentScale{ 1.0f };
        core::i32 mToneMap{ -1 };

        core::u32 mSceneColor{ 0xffffffffu };
        core::u32 mSceneDepth{ 0xffffffffu };
        core::u32 mScreenSampler{};

        SPointer mFftDisplacement{};
        SPointer mFftGradients{};
        SPointer mShadows{};
        core::u32 mShadowCount{};
        core::u32 mActor{};
    };

    // Keep these records in sync with base/Water_Helpers.slang. Using float4
    // groups avoids float3 array-stride differences between shader backends.
    struct WaterWaveGPU {
        core::float4 mDirectionAmplitudeFrequency{};
        core::float4 mPhaseHorizontal{};
    };
    struct WaterSurfaceGPU {
        core::float4x4 mWorld{};
        core::float4 mColorRoughness{};
        core::float4 mAttenuation{};// absorption color, attenuation distance
        core::float4 mOptics{};     // IOR, transmission, thickness, foam amount
        core::uint4 mGeometry{};    // first vertex, first index, columns, overlay flags
        core::uint4 mSimulation{};  // first wave, count, simulation type, FFT sample offset
        core::float4 mDebugPreviewColor{};
        core::float4 mFft{};// Reciprocal cascade lengths XYZ, active cascade count W.
        core::float4 mGeometryLod{};// Local camera XZ and focus radii XZ.
        core::float4x4 mWorldToLocal{};
        core::float4 mBounds{};
        core::float4 mScattering{};
        core::float4 mCoast{};
        core::float4 mCaustics{};
        SPointer mTerrainGrids{};
        core::uint2 mTerrainReserved{};
        SPointer mCoastField{};
        SPointer mCoastHistory{};
        core::float4 mCoastPatch{};
        core::float4 mCoastPrevious{};
        core::float4 mCoastSettings{};
        core::uint4 mCoastRange{};
        core::uint4 mAirResources{ 0xffffffffu };
        core::float2 mScreenSpace{};
        core::uint2 mRefractionTextures{ 0xffffffffu };
        SPointer mInteractors{};
        core::uint2 mInteractorRange{};
        core::float4 mDynamics{};// Wave speed, velocity damping, foam diffusion, orbital drift.
        core::uint4 mArtTextures{ 0xffffffffu };
        core::float4 mArtSettings{};// Foam tiling/contrast, detail-normal tiling/strength.
        core::float4 mArtScroll{};// Scroll XY, foam-mask strength, reserved.
        SPointer mPatches{};
        core::uint2 mPatchRange{};// First patch, patch count ( quadtree geometry ).
        SPointer mWakeField{};
        SPointer mWakeSources{};
        core::uint2 mWakeRange{};// First wake source, source count.
        SPointer mDisplacementField{};
        SPointer mGradientField{};
        SPointer mWaveField{};
        core::uint2 mDryRange{};
        SPointer mDryAreas{};
        SPointer mRiver{};
        core::uint2 mRiverReserved{};
        core::uint4 mRiverGrid{ 0, 0, kNoWaterRecord, kNoWaterRecord };
        core::float4 mLook{};// Crest light, underwater blend, debug view, wave height.
        core::float4 mRiverLook{};// Bank and rapids foam, length, reserved.
    };

    // Matches RiverVertex in base/WaterRiver_Helpers.slang.
    struct RiverVertexGPU {
        core::float4 mPosition{};// World position, metres from the middle.
        core::float4 mFlow{};    // Velocity XZ, foam, depth.
        core::float4 mPlace{};   // Slope XZ, share of the half width, metres from the source.
        core::float4 mJoin{};    // Share of the water it starts and ends in; reserved.
    };

    // Matches WaterDryArea in base/WaterDry_Helpers.slang.
    struct WaterDryAreaGPU {
        core::float4x4 mWorldToLocal{ 1.0f };
        eastl::array<core::float2, scene::SlabShape::kDirectionCount + 1> mSlabs{};
    };

    struct WaterWakeGPU {
        core::float4 mPositionAge{};// Water-local XZ, age in seconds, source radius in metres.
        core::float4 mStrength{};   // Displaced volume in cubic metres, reserved.
    };

    struct WaterPatchGPU {
        core::float4 mArea{}; // Local origin XZ, node size, reserved.
        core::float4 mMorph{};// Morph start and end distance ( local units ), reserved.
    };

    // CDLOD selection in the water's local frame. Level 0 is the finest; a node of level l is
    // drawn once the camera is beyond range( l - 1 ) of it, otherwise its four children are.
    // range( l ) = finest range * 2^l.
    struct WaterPatchSelection {
        core::float2 mDimensions{};
        core::float3 mCamera{};
        f32 mFinestRange{};
        u32 mTopLevel{};
        eastl::vector<WaterPatchGPU> *mPatches{};
        u32 mBudget{};

        MKT_NODISCARD auto GetRange( u32 level ) const -> f32 {
            return mFinestRange * static_cast<f32>( 1u << level );
        }

        // Distance from the camera to the node's square on the rest plane.
        MKT_NODISCARD auto GetDistance( const core::float2 &origin, f32 size ) const -> f32 {
            const core::float2 camera{ mCamera.x, mCamera.z };
            const auto closest{ glm::clamp( camera, origin, origin + size ) };
            return glm::length( core::float3{ camera.x - closest.x, mCamera.y, camera.y - closest.y } );
        }

        auto Select( const core::float2 &origin, f32 size, u32 level ) -> void {
            const bool outside{ glm::any( glm::greaterThanEqual( origin, mDimensions ) ) };

            if ( outside || mBudget == 0 ) {
                return;
            }

            if ( level > 0 && GetDistance( origin, size ) < GetRange( level - 1 ) ) {
                const auto half{ size * .5f };

                for ( u32 child{}; child < 4; ++child ) {
                    Select( origin + core::float2{ ( child & 1 ) * half, ( child >> 1 ) * half }, half, level - 1 );
                }

                return;
            }

            // The top level never morphs: nothing coarser follows it.
            const auto end{ level == mTopLevel ? eastl::numeric_limits<f32>::max() : GetRange( level ) };
            const auto previous{ level == 0 ? 0.0f : GetRange( level - 1 ) };
            const auto start{ level == mTopLevel ? end : previous + ( end - previous ) * kWaterMorphStartRatio };

            mPatches->push_back( { .mArea = { origin, size, 0.0f }, .mMorph = { start, end, 0.0f, 0.0f } } );
            --mBudget;
        }
    };

    // The finest node holds kWaterPatchQuads cells of the authored grid spacing; the top level is
    // the first whose node covers the whole plane. Roots tile the plane when it is not square.
    static auto SelectPatches( WaterSimulationModule::Plane &plane, const scene::WaterRenderComponent &water, f32 focusRange,
        const core::float4 &localCamera, eastl::vector<WaterPatchGPU> &patches ) -> void {
        const auto dimensions{ water.GetPlaneDimensions() };
        const auto resolution{ glm::max( water.GetPlaneResolution(), core::float2{ 1.0f } ) };
        const auto spacing{ glm::min( dimensions.x / resolution.x, dimensions.y / resolution.y ) };
        const auto finestSize{ spacing * kWaterPatchQuads };
        const auto largest{ glm::max( dimensions.x, dimensions.y ) };

        u32 topLevel{};

        while ( topLevel + 1 < kWaterMaxPatchLevels && finestSize * static_cast<f32>( 1u << topLevel ) < largest ) {
            ++topLevel;
        }

        WaterPatchSelection selection{
            .mDimensions = dimensions,
            .mCamera = core::float3{ localCamera },
            .mFinestRange = glm::max( focusRange, kWaterMinimumRangeToNodeSize * finestSize ),
            .mTopLevel = topLevel,
            .mPatches = &patches,
            .mBudget = kWaterMaxPatchesPerPlane,
        };

        const auto rootSize{ finestSize * static_cast<f32>( 1u << topLevel ) };
        const auto first{ patches.size() };

        for ( f32 z{}; z < dimensions.y; z += rootSize ) {
            for ( f32 x{}; x < dimensions.x; x += rootSize ) {
                selection.Select( { x, z }, rootSize, topLevel );
            }
        }

        plane.mPatchCount = core::as<u32>( patches.size() - first );
    }

    struct WaterInteractorGPU {
        core::float4 mPositionRadius{};// Water-local XYZ, world-space sphere radius.
        core::float4 mVelocityStrength{};// Water-axis velocity in m/s, acceleration scale.
        core::float4 mPreviousFoam{};// Swept centre XZ, contact foam rate, reserved.
    };

    static auto CreateWaterFftBuffer( FrameGraph &graph, cstr name ) -> FGBufferHandle {
        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetSizeBytes( sizeof( core::float4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
    }

    WaterSimulationModule::~WaterSimulationModule() = default;

    WaterSimulationModule::WaterSimulationModule( rhi::RenderResolution resolution )
        : mRefraction{ resolution },
          mResolution{ resolution } {
        SetScene( nullptr );
    }

    auto WaterSimulationModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
        mRefraction.SetCamera( camera );
    }

    auto WaterSimulationModule::SetScene( const scene::World *scene ) -> void {
        auto state{ scene ? scene->GetRenderState() :
            !mScene && mWorldState ? mWorldState : core::Ref<WorldRenderState>::New() };
        if ( mScene != scene || mWorldState != state ) {
            mPlanes.clear();
            mInteractorHistory.clear();
        }
        mWorldState = eastl::move( state );
        mWater = &mWorldState->GetWater();
        mScene = scene;
        mRefraction.SetWorld( scene );
    }

    auto WaterSimulationModule::GetRefraction() -> WaterRefractionModule & {
        return mRefraction;
    }

    auto WaterSimulationModule::PrepareWorldGraph() -> void {
        // The ocean FFT runs in the world's graph once there is FFT water; work stays registered.
        if ( !mWorldState || !mWater || !mScene ||
             ( !mWorldState->GetRenderGraph().HasWork( kWaterWorldWork ) && !WaterWorld::HasFftWater( *mScene ) ) ) {
            return;
        }

        auto *water{ mWater };

        mWorldState->GetRenderGraph().AddWork( kWaterWorldWork,
            [water]( FrameGraph &graph ) {
                water->RegisterWorldGraph( graph );
            },
            [water]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
                water->Prepare( context, blackboard );
            } );
    }

    auto WaterSimulationModule::CommitSimulation() -> void {
        for ( auto &plane: mPlanes ) {
            plane.mCoastOrigin = plane.mPendingCoastOrigin;
            plane.mCoastWorld = plane.mPendingCoastWorld;
            plane.mCoastTime = plane.mPendingCoastTime;
            plane.mOceanTime = plane.mPendingOceanTime;
            plane.mCoastInitialized = true;
        }
    }

    // Planes, waves, FFT cascades, coast and interactors: everything that depends on the world,
    // not on this view's colour. Path tracing registers it before tracing, which reads the surfaces.
    auto WaterSimulationModule::RegisterSimulation( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        mPlanes.clear();

        auto &info{ graph.GetOrCreate<WaterSimulationModuleInfo>() };
        info.mVertices = graph.Create( FGBufferDescription{}
            .SetName( "Water_Vertices" )
            .SetSizeBytes( MKT_SIZEOF( core::float3 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mIndices = graph.Create( FGBufferDescription{}
            .SetName( "Water_Indices" )
            .SetSizeBytes( MKT_SIZEOF( core::u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mWaves = graph.Create( FGBufferDescription{}
            .SetName( "Water_Waves" )
            .SetSizeBytes( sizeof( WaterWaveGPU ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mSurfaces = graph.Create( FGBufferDescription{}
            .SetName( "Water_Surfaces" )
            .SetSizeBytes( sizeof( WaterSurfaceGPU ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopySource |
                           rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        info.mCoast = CreateWaterFftBuffer( graph, "Water_Coast" );
        info.mCoastHistory = CreateWaterFftBuffer( graph, "Water_CoastHistory" );
        info.mCoastScratch = CreateWaterFftBuffer( graph, "Water_CoastScratch" );
        info.mInteractors = CreateWaterFftBuffer( graph, "Water_Interactors" );
        info.mPatches = CreateWaterFftBuffer( graph, "Water_Patches" );
        info.mWake = CreateWaterFftBuffer( graph, "Water_Wake" );
        info.mWakeSources = CreateWaterFftBuffer( graph, "Water_WakeSources" );
        info.mRivers = CreateWaterFftBuffer( graph, "Water_Rivers" );
        info.mDryAreas = CreateWaterFftBuffer( graph, "Water_DryAreas" );

        // The world graph evaluated the FFT before this view ( WaterWorld ).
        info.mFftGradients = graph.ImportBuffer( "Water_FftGradients", [this] {
            return mWater->GetStorage( WaterFftStorage::eGradients );
        } );
        info.mFftDisplacement = graph.ImportBuffer( "Water_FftDisplacement", [this] {
            return mWater->GetStorage( WaterFftStorage::eDisplacement );
        } );

        info.mArtSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Water_ArtTextureSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        {
            const auto &info{ graph.GetData<WaterSimulationModuleInfo>() };
            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };

            auto task{ FGTask::Transfer( "WaterSimulation_Prepare" ) };

            // Preparation captures device addresses after terrain growth has
            // finished; the graph must order these CPU recording callbacks too.
            task.CopySource( terrain.mGrids )
                .CopySource( terrain.mHeights )
                .CopySource( info.mFftDisplacement )
                .CopySource( info.mFftGradients );

            for ( const auto handle: { info.mVertices, info.mIndices, info.mWaves, info.mSurfaces, info.mCoast, info.mCoastHistory,
                      info.mCoastScratch, info.mInteractors, info.mPatches, info.mWake, info.mWakeSources, info.mRivers, info.mDryAreas } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                mUploads.Clear();
                FilterWaterSimulators( ctx, b );
            } ) );
        }

        // Raster and traced water sample the foam mask and the detail normals of every water.
        graph.SetFrameResourceSetup( "WaterSimulation_Prepare",
            [this]( FGNodeBuilder &builder, core::Blackboard & ) {
                mArtBindings.clear();
                if ( !mScene ) {
                    return;
                }
                for ( const auto [entity, water, tag]: mScene->GetRegistry()
                    .view<scene::WaterRenderComponent, scene::TagComponent>().each() ) {
                    if ( !tag.IsActive() ) {
                        continue;
                    }
                    TextureBindings bindings{};
                    const auto import{ [&]( const asset::AssetHandle<asset::Texture> &handle ) -> FGTextureHandle {
                        if ( const auto image{ handle.GetIfReady() }; image && image->GetDimension() == rhi::TextureDimension::eTexture2D ) {
                            // Uploads leave asset textures ready to sample, and nothing in the graph writes them.
                            // This pass only stores their descriptor indices, so it declares no use.
                            return builder.ImportTexture( image->GetResource(), rhi::ResourceUsage{
                                .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                                .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
                                .mLayout = rhi::TextureLayoutBits::ShaderResource,
                            } );
                        }
                        return {};
                    } };
                    bindings.mFoam = import( water.GetFoamTexture() );
                    bindings.mNormal = import( water.GetDetailNormalTexture() );
                    if ( bindings.mFoam.mHandle || bindings.mNormal.mHandle ) {
                        mArtBindings.emplace( entity, bindings );
                    }
                }
            } );

        {
            const auto &waterData{ graph.GetData<WaterSimulationModuleInfo>() };

            graph.AddTask( FGTask::Transfer( "WaterSimulation_Filter" )
                .CopyDestination( waterData.mVertices )
                .CopyDestination( waterData.mIndices )
                .CopyDestination( waterData.mWaves )
                .CopyDestination( waterData.mSurfaces )
                .CopyDestination( waterData.mInteractors )
                .CopyDestination( waterData.mPatches )
                .CopyDestination( waterData.mWakeSources )
                .CopyDestination( waterData.mRivers )
                .CopyDestination( waterData.mDryAreas )
                .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                    mUploads.Submit( ctx );
                } ) );
        }

        RegisterCoastPass( graph );
        RegisterWakePass( graph );
    }

    // The raster water surface over this view's colour: scene snapshots, the plane pass, coast
    // history and the underwater medium. Requires RegisterSimulation earlier in the same graph.
    // The geometry every draw of the surface reads.
    static auto GetSurfaceParameters( RasterContext &ctx, const core::Blackboard &b ) -> WaterParameters {
        const auto &info{ b.Get<WaterSimulationModuleInfo>() };
        return WaterParameters{
            .mVertices = ctx.GetAddress( info.mVertices ),
            .mIndices = ctx.GetAddress( info.mIndices ),
            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
            .mSurfaces = ctx.GetAddress( info.mSurfaces ),
            .mWaves = ctx.GetAddress( info.mWaves ),
            .mFftDisplacement = ctx.GetAddress( info.mFftDisplacement ),
            .mFftGradients = ctx.GetAddress( info.mFftGradients ),
        };
    }

    // Quadtree planes draw one patch instance per selected node.
    static auto DrawPlane( RasterContext &ctx, const WaterParameters &parameters, const WaterSimulationModule::Plane &plane ) -> void {
        ctx.SetParameters( parameters );

        if ( plane.mIsRiver ) {
            ctx.Draw( ( plane.mRiverRows - 1 ) * ( kRiverColumns - 1 ) * 6 );
        }
        else if ( plane.mPatchCount > 0 ) {
            ctx.Draw( kWaterPatchVertexCount, plane.mPatchCount );
        }
        else {
            ctx.Draw( plane.mIndexCount );
        }
    }

    auto WaterSimulationModule::RegisterSceneCopy( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<WaterSimulationModuleInfo>() };
        const auto colorTarget{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        // Immutable pre-water HDR/depth snapshots serve both screen-space reflection
        // and refraction. Declare the copy and shader reads through the graph below;
        // sampling the live attachments would let water reflect/refract itself.
        // https://alextardif.com/Water.html
        const auto [sceneWidth, sceneHeight]{ rhi::InferDimensions( mResolution ) };
        auto snapshot{ FGTextureDescription{}
            .SetWidth( sceneWidth )
            .SetHeight( sceneHeight )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) };

        info.mSceneDepth = graph.Create( snapshot
            .SetName( "Water_SceneDepth" )
            .SetFormat( rhi::Format::eD32 ) );

        // World text is drawn into the copy ( TextRenderModule::RegisterTextBehindWater ).
        info.mSceneColor = graph.Create( snapshot
            .SetName( "Water_SceneColor" )
            .SetFormat( rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest | rhi::TextureUsageFlagsBits::RenderTarget ) );

        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Water_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        graph.AddTask( FGTask::Transfer( "WaterSimulation_Snapshot" )
            .CopySource( colorTarget )
            .CopySource( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .CopyDestination( info.mSceneColor )
            .CopyDestination( info.mSceneDepth )
            .RunsWhen( [this] { return HasWater(); } )
            .Executes( [this, colorTarget]( TransferContext &ctx, core::Blackboard &b ) {
                if ( mPlanes.empty() ) {
                    return;
                }

                const auto &water{ b.Get<WaterSimulationModuleInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                const rhi::TextureSlice slice{ .mWidth = static_cast<core::u32>( width ), .mHeight = static_cast<core::u32>( height ) };
                ctx.CopyTexture( colorTarget, slice, water.mSceneColor, slice );
                ctx.CopyTexture( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, slice, water.mSceneDepth, slice );
            } ) );
    }

    auto WaterSimulationModule::RegisterSurface( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<WaterSimulationModuleInfo>() };
        const auto colorTarget{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Water_Plane" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "WaterPlane_Vert.slang", FGStageType::eVertex )
            .PushShader( "WaterPlane_Frag.slang", FGStageType::ePixel ) );

        {
            const auto &waterData{ graph.GetData<WaterSimulationModuleInfo>() };

            auto task{ FGTask::Raster( "WaterSimulation_Render" ) };

            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };

            DeclareActorReads( graph, task );
            task.Reads( terrain.mGrids )
                .Reads( terrain.mHeights )
                .Reads( terrain.mHoles )
                .Reads( waterData.mCoast )
                .Reads( waterData.mWake )
                .Reads( waterData.mWaves )
                .Reads( waterData.mSurfaces )
                .Reads( waterData.mFftDisplacement )
                .Reads( waterData.mFftGradients )
                .Reads( waterData.mInteractors )
                .Reads( waterData.mDryAreas )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .ColorAttachment( colorTarget );

            if ( const auto *refraction{ graph.TryGetData<WaterRefractionInfo>() } ) {
                for ( const auto &layer: refraction->mLayers ) {
                    task.Reads( layer.mColor )
                        .Reads( layer.mDepth );
                }
            }

            task.Reads( waterData.mSceneColor )
                .Reads( waterData.mSceneDepth );
            const auto &shadows{ graph.GetData<ShadowMapInfo>() };
            task.Reads( shadows.mRecordsBuffer );
            for ( const auto map: shadows.mMaps ) {
                task.Reads( map );
            }
            if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mAerialRadiance.mHandle != 0 ) {
                task.Reads( atmosphere->mParameters )
                    .Reads( atmosphere->mAerialRadiance )
                    .Reads( atmosphere->mAerialTransmittance );
            }
            const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };
            task.Reads( graph.GetData<PrepassModuleInfo>().mLightsBuffer );
            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                DeclareCloudShadowReads( task, *clouds );
            }

            for ( const auto texture: { lighting.mPrefilterCubeRT, lighting.mAtmospherePrefilter, lighting.mIrradianceCubeRT, lighting.mBrdfColorTarget } ) {
                task.Reads( texture );
            }

            ReadReflectionProbes( task, graph );

            graph.AddTask( task.RunsWhen( [this] { return HasWater(); } )
                .Executes( [this, colorTarget]( RasterContext &ctx, core::Blackboard &b ) {
                if ( !mScene || !mCamera || mPlanes.empty() ) {
                    return;
                }

                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                    .AddRenderTarget( colorTarget, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );

                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( static_cast<float>( width ), static_cast<float>( height ) ) ) );

                ctx.Bind( info.mPipeline );

                auto params{ GetSurfaceParameters( ctx, b ) };

                params.mSceneColor = ctx.GetSRV( info.mSceneColor );
                params.mSceneDepth = ctx.GetSRV( info.mSceneDepth );
                params.mScreenSampler = ctx.GetSampler( info.mSampler );
                const auto &lighting{ b.Get<GeomShadingModuleInfo>() };
                const auto &prepass{ b.Get<PrepassModuleInfo>() };
                params.mLights = ctx.GetAddress( prepass.mLightsBuffer );
                params.mShadows = ctx.GetAddress( b.Get<ShadowMapInfo>().mRecordsBuffer );
                params.mShadowCount = b.Get<ShadowMapInfo>().mRecordCount;
                params.mLightCount = prepass.mActiveLightCount;
                const bool atmosphere{ mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eAtmosphere };
                const auto environment{ mScene->GetEnvironmentMaterial() };

                if ( atmosphere || ( mScene->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eEnvironmentMap && environment ) ) {
                    params.mEnvironment = ctx.GetSRV( atmosphere ? lighting.mAtmospherePrefilter : lighting.mPrefilterCubeRT );
                    params.mIrradiance = ctx.GetSRV( lighting.mIrradianceCubeRT );
                    params.mBrdf = ctx.GetSRV( lighting.mBrdfColorTarget );
                    params.mSampler = ctx.GetSampler( lighting.mSkyboxCubeSampler );
                    params.mEnvironmentScale = mScene->GetEnvironmentIntensity();
                }

                for ( const auto &plane: mPlanes ) {
                    DrawPlane( ctx, params, plane );
                    ++params.mSurface;
                }

                ctx.EndRender();
            } ) );
        }

        RegisterCoastHistory( graph );
    }

    auto WaterSimulationModule::RegisterCoastHistory( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<WaterSimulationModuleInfo>() };

        graph.AddTask( FGTask::Transfer( "Pass_WaterCoastHistory" )
            .CopySource( info.mCoast )
            .CopyDestination( info.mCoastHistory )
            .RunsWhen( [this] { return HasWater(); } )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                if ( mPlanes.empty() ) {
                    return;
                }
                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                ctx.CopyBuffer( info.mCoast, info.mCoastHistory );
            } ) );
    }

    auto WaterSimulationModule::GetTracedGrid( const scene::World &world, const entt::entity water ) -> core::uint2 {
        const auto &component{ world.GetRegistry().get<scene::WaterRenderComponent>( water ) };

        if ( component.GetShape() == scene::WaterShape::eRiver ) {
            const auto *river{ world.GetRegistry().try_get<scene::RiverState>( water ) };
            return river ? core::uint2{ kRiverColumns, river->mCourse->GetSections().size() } : core::uint2{ 0 };
        }

        if ( component.GetShape() != scene::WaterShape::ePlane ) {
            return core::uint2{ 0 };
        }

        return component.GetAppearance().mInfiniteOcean ? core::uint2{ kTracedOceanSide } : core::uint2{ component.GetPlaneResolution() } + 1u;
    }

    auto WaterSimulationModule::GetTracedGrid( const entt::entity water ) const -> core::uint2 {
        return mScene ? GetTracedGrid( *mScene, water ) : core::uint2{ 0 };
    }

    auto WaterSimulationModule::GetPlanes() const -> const eastl::vector<Plane> & {
        return mPlanes;
    }

    auto WaterSimulationModule::HasWater() const -> bool {
        return mScene && mScene->HasAny<scene::WaterRenderComponent>();
    }

    // Whether any pixel's lens may be under water: waves reach over the rest level, and
    // WaterMedium_Frag asks each pixel.
    auto WaterSimulationModule::IsCameraUnderwater() const -> bool {
        if ( !mScene || !mCamera ) {
            return false;
        }

        const auto position{ mCamera->GetPosition() };
        for ( const auto &plane: mPlanes ) {
            const auto &water{ mScene->GetRegistry().get<scene::WaterRenderComponent>( plane.mEntity ) };
            if ( !water.GetAppearance().mUnderwaterScatteringEnabled ) {
                continue;
            }

            if ( plane.mIsRiver ) {
                const auto *river{ mScene->GetRegistry().try_get<scene::RiverState>( plane.mEntity ) };
                const auto place{ river ? river->mCourse->Find( position ) : eastl::nullopt };

                if ( place && position.y < place->mSection.mPosition.y + kWaterlineMargin ) {
                    return true;
                }

                continue;
            }

            const auto *simulation{ mScene->GetRegistry().try_get<scene::WaterSimulationComponent>( plane.mEntity ) };
            const f32 margin{ kWaterlineMargin + ( simulation ? simulation->GetWaveHeight() : 0.0f ) };
            const auto world{ mScene->GetRegistry().get<scene::TransformComponent>( plane.mEntity ).GetWorldTransform() };
            const auto local{ core::float3{ glm::inverse( world ) * core::float4{ position, 1.0f } } };
            const auto size{ water.GetPlaneDimensions() };
            const auto depth{ -local.y * glm::length( core::float3{ world[1] } ) };

            const bool inside{ water.GetAppearance().mInfiniteOcean ||
                ( local.x >= 0.0f && local.z >= 0.0f && local.x <= size.x && local.z <= size.y ) };
            if ( inside && depth > -margin && depth < water.GetAppearance().mMaximumDepth ) {
                return true;
            }
        }

        return false;
    }

    auto WaterSimulationModule::RegisterMedium( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_UnderwaterPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "WaterMedium_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Transfer( "Pass_WaterMediumSnapshot" )
            .CopySource( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .CopyDestination( graph.GetData<WaterSimulationModuleInfo>().mSceneColor )
            .RunsWhen( [this] { return HasWater(); } )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                if ( !IsCameraUnderwater() ) {
                    return;
                }

                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                const rhi::TextureSlice slice{ .mWidth = as<u32>( width ), .mHeight = as<u32>( height ) };
                ctx.CopyTexture( b.Get<GeomShadingModuleInfo>().mColorImage, slice, b.Get<WaterSimulationModuleInfo>().mSceneColor, slice );
            } ) );

        {
            const auto &info{ graph.GetData<WaterSimulationModuleInfo>() };
            const auto &shadows{ graph.GetData<ShadowMapInfo>() };
            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };

            auto task{ FGTask::Raster( "Pass_WaterMediumScattering" ) };

            // The surface where each pixel leaves the lens, and what light its waves gather below.
            task.Reads( info.mSurfaces )
                .Reads( info.mWaves )
                .Reads( info.mCoast )
                .Reads( info.mWake )
                .Reads( info.mDryAreas )
                .Reads( info.mFftDisplacement )
                .Reads( info.mFftGradients )
                .Reads( terrain.mGrids )
                .Reads( terrain.mHeights )
                .Reads( terrain.mHoles )
                .Reads( info.mSceneColor )
                .Reads( info.mSceneDepth )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .Reads( graph.GetData<PrepassModuleInfo>().mLightsBuffer )
                .Reads( shadows.mRecordsBuffer );

            for ( const auto map: shadows.mMaps ) {
                task.Reads( map );
            }

            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                DeclareCloudShadowReads( task, *clouds );
            }

            task.ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage );

            graph.AddTask( task.RunsWhen( [this] { return HasWater(); } )
                .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) {
                if ( !IsCameraUnderwater() ) {
                    return;
                }

                const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                const auto &prepass{ b.Get<PrepassModuleInfo>() };
                const auto &shadows{ b.Get<ShadowMapInfo>() };
                struct Parameters {
                    SPointer mCamera{};
                    SPointer mSurfaces{};
                    SPointer mLights{};
                    SPointer mShadows{};
                    u32 mSource{};
                    u32 mDepth{};
                    u32 mOpaqueDepth{};
                    u32 mSampler{};
                    u32 mSurfaceCount{};
                    u32 mLightCount{};
                    u32 mShadowCount{};
                } parameters{};
                parameters.mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData );
                parameters.mSurfaces = ctx.GetAddress( info.mSurfaces );
                parameters.mLights = ctx.GetAddress( prepass.mLightsBuffer );
                parameters.mShadows = ctx.GetAddress( shadows.mRecordsBuffer );
                parameters.mSource = ctx.GetSRV( info.mSceneColor );
                parameters.mDepth = ctx.GetSRV( prepass.mPrepassDepthTarget );
                parameters.mOpaqueDepth = ctx.GetSRV( info.mSceneDepth );
                parameters.mSampler = ctx.GetSampler( info.mSampler );
                parameters.mSurfaceCount = as<u32>( mPlanes.size() );
                parameters.mLightCount = prepass.mActiveLightCount;
                parameters.mShadowCount = shadows.mRecordCount;

                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eClear ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport{ width, height } ) );
                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
        }
    }

    auto WaterSimulationModule::RegisterCoastPass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_CoastSimulation" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterCoast_Comp.slang", FGStageType::eCompute ) ) };

        // Separate passes supply the UAV dependencies for explicit wave substeps.
        // Odd substep counts always finish in mCoast; scratch never becomes history.
        for ( core::u32 step{}; step < kWaterCoastMaximumSteps; ++step ) {
            const auto name{ string::Format( "WaterSimulation_Coast_{}", step ) };
            graph.AddTask( FGTask::Compute( name )
                .RunsWhen( [this] { return HasWater(); } )
                .Executes( [this, pipeline, step]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( mPlanes.empty() ) {
                        return;
                    }
                    const auto &info{ b.Get<WaterSimulationModuleInfo>() };
                    struct Parameters {
                        SPointer mSurfaces{};
                        SPointer mWaves{};
                        SPointer mDisplacement{};
                        SPointer mGradients{};
                        SPointer mInput{};
                        SPointer mOutput{};
                        core::u32 mSurface{};
                        core::u32 mStep{};
                        core::u32 mStepCount{};
                    } parameters{
                        .mSurfaces = ctx.GetAddress( info.mSurfaces ),
                        .mWaves = ctx.GetAddress( info.mWaves ),
                        .mDisplacement = ctx.GetAddress( info.mFftDisplacement ),
                        .mGradients = ctx.GetAddress( info.mFftGradients ),
                        .mInput = ctx.GetAddress( step == 0 ? info.mCoastHistory :
                            step % 2 == 1 ? info.mCoast : info.mCoastScratch ),
                        .mOutput = ctx.GetAddress( step % 2 == 0 ? info.mCoast : info.mCoastScratch ),
                        .mStep = step,
                    };
                    ctx.Bind( pipeline );
                    for ( core::u32 index{}; index < mPlanes.size(); ++index ) {
                        if ( step >= mPlanes[index].mCoastSteps ) {
                            continue;
                        }
                        parameters.mSurface = index;
                        parameters.mStepCount = mPlanes[index].mCoastSteps;
                        ctx.SetParameters( parameters );
                        ctx.Dispatch( kWaterCoastSide / kWaterFftTileSize, kWaterCoastSide / kWaterFftTileSize, 1 );
                    }
                } ) );
            graph.SetFrameResourceSetup( name,
                [this, step]( FGNodeBuilder &builder, core::Blackboard &b ) {
                    const auto &water{ b.Get<WaterSimulationModuleInfo>() };
                    const auto &terrain{ b.Get<TerrainModuleInfo>() };
                    for ( const auto buffer: { water.mSurfaces, water.mWaves, water.mFftDisplacement,
                        water.mFftGradients, water.mInteractors, terrain.mGrids, terrain.mHeights, terrain.mHoles } ) {
                        builder.UseResource( buffer, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    }
                    builder.UseResource( step == 0 ? water.mCoastHistory : step % 2 == 1 ? water.mCoast : water.mCoastScratch,
                        FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( step % 2 == 0 ? water.mCoast : water.mCoastScratch,
                        FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                } );
        }
    }

    // Kelvin wakes from point sources ( WaterWake_Comp ). A source is dropped each time an
    // interactor has moved an eighth of its Kelvin wavelength, carrying the volume its sphere
    // swept since the last drop, so the sum over the path does not depend on the spacing.
    auto WaterSimulationModule::EmitWakeSources( core::f64 time ) -> void {
        // A seek backwards restarts the wakes; old sources retire after their lifetime.
        eastl::erase_if( mWakeSources, [time]( const WakeSource &source ) {
            return source.mBirth > time || time - source.mBirth > kWaterWakeLifetime;
        } );

        eastl::unordered_map<entt::entity, core::float3> emitters{};

        for ( const auto &[entity, history]: mInteractorHistory ) {
            const auto *interaction{ mScene->GetRegistry().try_get<scene::WaterInteractorComponent>( entity ) };
            const auto speed{ glm::length( core::float2{ history.mVelocity.x, history.mVelocity.z } ) };

            if ( !interaction || speed < kWaterWakeMinimumSpeed ) {
                continue;
            }

            const auto last{ mWakeEmitters.find( entity ) };

            if ( last == mWakeEmitters.end() ) {
                emitters.emplace( entity, history.mPosition );
                continue;
            }

            const auto wavelength{ glm::two_pi<f32>() * speed * speed / kWaterGravity };
            const auto spacing{ glm::clamp( wavelength * kWaterWakeSpacingRatio, kWaterWakeMinimumSpacing, kWaterWakeMaximumSpacing ) };
            const auto travelled{ glm::distance( core::float2{ last->second.x, last->second.z }, core::float2{ history.mPosition.x, history.mPosition.z } ) };

            if ( travelled < spacing ) {
                emitters.emplace( entity, last->second );
                continue;
            }

            const auto radius{ glm::clamp( interaction->mRadius, .1f, 8.0f ) };
            const auto volume{ glm::pi<f32>() * radius * radius * travelled };

            mWakeSources.push_back( WakeSource{
                .mPosition = history.mPosition,
                .mBirth = time,
                .mRadius = radius,
                .mStrength = kWaterWakeVolumeScale * glm::clamp( interaction->mStrength, 0.0f, 10.0f ) * volume,
            } );
            emitters.emplace( entity, history.mPosition );
        }

        mWakeEmitters = eastl::move( emitters );

        // Over budget, the oldest sources go first: they are the weakest.
        if ( mWakeSources.size() > kWaterMaxWakeSources ) {
            mWakeSources.erase( mWakeSources.begin(), mWakeSources.end() - kWaterMaxWakeSources );
        }
    }

    auto WaterSimulationModule::RegisterWakePass( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Water_WakePipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterWake_Comp.slang", FGStageType::eCompute ) ) };

        const auto &info{ graph.GetData<WaterSimulationModuleInfo>() };

        graph.AddTask( FGTask::Compute( "WaterSimulation_Wake" )
            .Reads( info.mSurfaces )
            .Reads( info.mWakeSources )
            .Writes( info.mWake )
            .RunsWhen( [this] { return HasWater(); } )
            .Executes( [this, pipeline]( ComputeContext &ctx, core::Blackboard &b ) {
                const auto &data{ b.Get<WaterSimulationModuleInfo>() };
                struct Parameters {
                    SPointer mSurfaces{};
                    core::u32 mSurface{};
                } parameters{ .mSurfaces = ctx.GetAddress( data.mSurfaces ) };

                ctx.Bind( pipeline );

                // Planes without sources read no wake ( mWakeRange ), so their cells are not cleared.
                for ( core::u32 index{}; index < mPlanes.size(); ++index ) {
                    if ( mPlanes[index].mWakeCount == 0 ) {
                        continue;
                    }

                    parameters.mSurface = index;
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( kWaterCoastSide / kWaterFftTileSize, kWaterCoastSide / kWaterFftTileSize, 1 );
                }
            } ) );
    }

    // Every river as rows of kRiverColumns points from its left bank to its right.
    auto WaterSimulationModule::UpdateRiverStrips( TransferContext &ctx, const FGBufferHandle target ) -> void {
        const auto &registry{ mScene->GetRegistry() };
        eastl::vector<RiverSource> sources{};
        u32 vertexCount{};

        for ( auto &plane: mPlanes ) {
            if ( plane.mIsRiver ) {
                const auto &river{ registry.get<scene::RiverComponent>( plane.mEntity ) };
                const auto &course{ registry.get<scene::RiverState>( plane.mEntity ).mCourse };
                sources.push_back( { .mEntity = plane.mEntity, .mCourse = course, .mFlow = river.GetFlow(), .mRevision = river.GetRevision() } );
                plane.mFirstRiverVertex = vertexCount;
                plane.mRiverRows = as<u32>( course->GetSections().size() );
                vertexCount += plane.mRiverRows * kRiverColumns;
            }
        }

        const bool isNew{ ctx.EnsureBufferCapacity( target, eastl::max<usize>( vertexCount, 1 ) * sizeof( RiverVertexGPU ) ) };

        if ( !isNew && sources == mRiverSources ) {
            return;
        }

        mRiverSources = eastl::move( sources );
        eastl::vector<RiverVertexGPU> vertices{};
        vertices.reserve( vertexCount );

        for ( const auto &source: mRiverSources ) {
            const auto &sections{ source.mCourse->GetSections() };
            const auto joinLength{ glm::max( registry.get<scene::RiverComponent>( source.mEntity ).GetSettings().mJoinLength, .01f ) };
            const f32 length{ source.mCourse->GetLength() };
            const auto first{ vertices.size() };

            for ( const auto &section: sections ) {
                for ( u32 column{}; column < kRiverColumns; ++column ) {
                    const f32 across{ static_cast<f32>( column ) / ( kRiverColumns - 1 ) };
                    const f32 share{ ( 2.0f * across - 1.0f ) * scene::RiverCourse::kOverhang };
                    const f32 offset{ share * section.mHalfWidth };
                    const f32 drag{ 1.0f - kRiverBankDrag * glm::min( share * share, 1.0f ) };
                    auto position{ section.mPosition + section.mAcross * offset };
                    auto velocity{ section.mAlong * section.mSpeed * drag };
                    f32 depth{ scene::RiverCourse::GetBedDepth( section, offset ) };
                    f32 foam{};

                    if ( source.mFlow ) {
                        const auto cell{ source.mFlow->Sample( section.mDistance / glm::max( length, 1.0f ), across ) };
                        position.y += cell.x;
                        depth += cell.x;
                        velocity = section.mAlong * cell.y + section.mAcross * cell.z;
                        foam = cell.w;
                    }

                    vertices.push_back( {
                        .mPosition = { position, offset },
                        .mFlow = { velocity.x, velocity.z, foam, depth },
                        .mPlace = { 0.0f, 0.0f, share, section.mDistance },
                        .mJoin = { glm::clamp( 1.0f - section.mDistance / joinLength, 0.0f, 1.0f ),
                            glm::clamp( 1.0f - ( length - section.mDistance ) / joinLength, 0.0f, 1.0f ), 0.0f, 0.0f },
                    } );
                }
            }

            // The slope, from the neighbours on either side.
            const auto rows{ as<u32>( sections.size() ) };
            const auto at{ [&]( const u32 row, const u32 column ) { return core::float3{ vertices[first + row * kRiverColumns + column].mPosition }; } };

            for ( u32 row{}; row < rows; ++row ) {
                for ( u32 column{}; column < kRiverColumns; ++column ) {
                    const auto along{ at( glm::min( row + 1, rows - 1 ), column ) - at( glm::max( row, 1u ) - 1, column ) };
                    const auto across{ at( row, glm::min( column + 1, kRiverColumns - 1 ) ) - at( row, glm::max( column, 1u ) - 1 ) };
                    const auto normal{ glm::cross( across, along ) };
                    const f32 up{ glm::max( glm::abs( normal.y ), 1e-4f ) * ( normal.y < 0.0f ? -1.0f : 1.0f ) };
                    auto &vertex{ vertices[first + row * kRiverColumns + column] };
                    vertex.mPlace.x = -normal.x / up;
                    vertex.mPlace.y = -normal.z / up;
                }
            }
        }

        if ( !vertices.empty() ) {
            mUploads.Upload( target, 0, vertices.data(), vertices.size() * sizeof( RiverVertexGPU ) );
        }
    }

    auto WaterSimulationModule::FilterWaterSimulators( TransferContext &ctx, core::Blackboard &b ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mScene ) {
            mPlanes.clear();
            return;
        }

        bool dirty{};
        eastl::vector<Plane> planes{};

        for ( const auto [entity, water, tag, transform]:
            mScene->GetRegistry().view<scene::WaterRenderComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
            const auto *river{ mScene->GetRegistry().try_get<scene::RiverState>( entity ) };
            const bool isRiver{ water.GetShape() == scene::WaterShape::eRiver && river && !river->mCourse->GetSections().empty() };

            if ( !tag.IsActive() || ( water.GetShape() != scene::WaterShape::ePlane && !isRiver ) ) {
                continue;
            }

            const auto index{ planes.size() };
            // Revisions also cover appearance edits. Rebuild the rest mesh only
            // when its dimensions/resolution change, independently per renderer.
            dirty |= index >= mPlanes.size() ||
                     ( mPlanes[index].mEntity != entity ) || mPlanes[index].mIsRiver != isRiver ||
                     ( !water.IsRevision( mPlanes[index].mRevision ) &&
                         ( mPlanes[index].mDimensions != water.GetPlaneDimensions() ||
                             ( mPlanes[index].mResolution != water.GetPlaneResolution() ) ) );

            planes.push_back( Plane{
                .mEntity = entity,
                .mRevision = water.GetRevision(),
                .mIsRiver = isRiver,
                .mDimensions = water.GetPlaneDimensions(),
                .mResolution = water.GetPlaneResolution() } );
        }

        if ( dirty || planes.size() != mPlanes.size() ) {
            eastl::vector<core::u32> indices{};
            eastl::vector<core::float3> vertices{};

            for ( auto &plane: planes ) {
                if ( plane.mIsRiver ) {
                    continue;
                }

                const auto &water{ mScene->GetRegistry().get<scene::WaterRenderComponent>( plane.mEntity ) };

                const auto resolution{ water.GetPlaneResolution() };
                const auto dimensions{ water.GetPlaneDimensions() };

                const auto xCells{ static_cast<core::u32>( resolution.x ) };
                const auto zCells{ static_cast<core::u32>( resolution.y ) };

                const auto columns{ xCells + 1 };

                plane.mFirstVertex = static_cast<core::u32>( vertices.size() );
                plane.mFirstIndex = static_cast<core::u32>( indices.size() );
                plane.mIndexCount = xCells * zCells * 6;

                vertices.reserve( vertices.size() + columns * ( zCells + 1 ) );
                indices.reserve( indices.size() + plane.mIndexCount );

                for ( core::u32 row{}; row <= zCells; ++row ) {
                    for ( core::u32 col{}; col <= xCells; ++col ) {
                        vertices.emplace_back( col * dimensions.x / xCells, 0.f, row * dimensions.y / zCells );
                    }
                }

                for ( core::u32 row{}; row < zCells; ++row ) {
                    for ( core::u32 col{}; col < xCells; ++col ) {
                        const auto a{ row * columns + col };
                        const auto c{ a + columns };

                        for ( const auto index: { a, c, a + 1, a + 1, c, c + 1 } ) {
                            indices.push_back( index );
                        }
                    }
                }
            }

            if ( !planes.empty() ) {
                const auto &info{ b.Get<WaterSimulationModuleInfo>() };

                ctx.EnsureBufferCapacity( info.mVertices, eastl::max<usize>( vertices.size(), 1 ) * sizeof( core::float3 ) );
                ctx.EnsureBufferCapacity( info.mIndices, eastl::max<usize>( indices.size(), 1 ) * sizeof( core::u32 ) );

                if ( !vertices.empty() ) {
                    mUploads.Upload( info.mVertices, 0, vertices.data(), vertices.size() * sizeof( core::float3 ) );
                    mUploads.Upload( info.mIndices, 0, indices.data(), indices.size() * sizeof( core::u32 ) );
                }
            }

            mPlanes = eastl::move( planes );
        }
        else {
            for ( core::usize index{}; index < mPlanes.size(); ++index ) {
                mPlanes[index].mRevision = planes[index].mRevision;
            }
        }

        UpdateRiverStrips( ctx, b.Get<WaterSimulationModuleInfo>().mRivers );

        // Only these small records change each frame. Rest vertices and indices
        // remain device-local until plane dimensions/resolution actually change.
        eastl::vector<WaterSurfaceGPU> surfaces{};
        eastl::vector<WaterWaveGPU> waves{};

        const auto &coastInfo{ b.Get<WaterSimulationModuleInfo>() };
        const auto &terrainInfo{ b.Get<TerrainModuleInfo>() };
        const auto coastBytes{ mPlanes.size() * kWaterCoastSide * kWaterCoastSide * sizeof( core::float4 ) };
        const bool coastReplaced{ ctx.EnsureBufferCapacity( coastInfo.mCoast, coastBytes ) };
        const bool historyReplaced{ ctx.EnsureBufferCapacity( coastInfo.mCoastHistory, coastBytes ) };
        ctx.EnsureBufferCapacity( coastInfo.mCoastScratch, coastBytes );
        ctx.EnsureBufferCapacity( coastInfo.mWake, coastBytes );
        eastl::vector<WaterDryAreaGPU> dryAreas{};

        for ( const auto &area: scene::GetDryAreas( *mScene ) ) {
            auto &record{ dryAreas.push_back() };
            record.mWorldToLocal = area.mWorldToLocal;
            eastl::copy( area.mShape.mSlabs.begin(), area.mShape.mSlabs.end(), record.mSlabs.begin() );
        }

        eastl::vector<WaterWakeGPU> wakes{};
        eastl::vector<WaterInteractorGPU> interactors{};
        eastl::vector<WaterPatchGPU> patches{};
        eastl::unordered_map<entt::entity, InteractorHistory> currentInteractions{};
        const auto interactionTime{ mScene->GetTime().mPreviewTime };
        for ( const auto [entity, interaction, transform, tag]: mScene->GetRegistry()
            .view<scene::WaterInteractorComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() || !interaction.mEnabled ) {
                continue;
            }
            const core::float3 position{ transform.GetWorldTransform() * core::float4{ interaction.mOffset, 1.0f } };
            InteractorHistory sample{ .mPosition = position, .mTime = interactionTime };
            if ( const auto previous{ mInteractorHistory.find( entity ) }; previous != mInteractorHistory.end() ) {
                const auto delta{ interactionTime - previous->second.mTime };
                // First appearances, seeks, long gaps and teleports do not inject enormous impulses.
                if ( delta > 0.0 && delta <= .25 && glm::distance( position, previous->second.mPosition ) < 10.0f ) {
                    sample.mVelocity = ( position - previous->second.mPosition ) / core::as<float>( delta );
                }
                else if ( delta == 0.0 ) {
                    sample.mVelocity = previous->second.mVelocity;
                }
            }
            currentInteractions.emplace( entity, sample );
        }
        mInteractorHistory = eastl::move( currentInteractions );
        EmitWakeSources( interactionTime );
        eastl::vector<entt::entity> interactorOrder{};
        interactorOrder.reserve( mInteractorHistory.size() );
        for ( const auto &[entity, history]: mInteractorHistory ) {
            interactorOrder.push_back( entity );
        }
        const auto focus{ mCamera ? mCamera->GetPosition() : core::float3{} };
        eastl::sort( interactorOrder.begin(), interactorOrder.end(), [&]( entt::entity left, entt::entity right ) {
            const auto leftDistance{ glm::distance( mInteractorHistory.at( left ).mPosition, focus ) };
            const auto rightDistance{ glm::distance( mInteractorHistory.at( right ).mPosition, focus ) };
            return leftDistance == rightDistance ? entt::to_integral( left ) < entt::to_integral( right ) : leftDistance < rightDistance;
        } );

        for ( auto &plane: mPlanes ) {
            const auto &water{ mScene->GetRegistry().get<scene::WaterRenderComponent>( plane.mEntity ) };
            const auto material{ water.GetMaterial() };
            const auto &optics{ material->GetOpenPbr() };
            WaterSurfaceGPU surface{};
            surface.mWorld = mScene->GetRegistry().get<scene::TransformComponent>( plane.mEntity ).GetWorldTransform();
            // OpenPBR's water: the base colour, specular roughness and IOR at the surface, and the
            // transmission colour reached at its depth in the body.
            surface.mColorRoughness = { optics.mBase.mColor * optics.mBase.mWeight, glm::clamp( optics.mSpecular.mRoughness, kWaterMinimumRoughness, 1.0f ) };
            surface.mAttenuation = { optics.mTransmission.mColor, optics.mTransmission.mDepth };
            surface.mOptics = { optics.mSpecular.mIor, optics.mTransmission.mWeight, kWaterRefractionThickness, water.GetFoamAmount() };
            surface.mDebugPreviewColor = { water.GetDebugPreviewColor(), 1.0f };
            surface.mGeometry = { plane.mFirstVertex, plane.mFirstIndex, static_cast<core::u32>( water.GetPlaneResolution().x ) + 1,
                ( water.IsGridVisible() ? 1u : 0u ) | ( water.AreVerticesVisible() ? 2u : 0u ) };

            const auto &appearance{ water.GetAppearance() };
            surface.mArtSettings = { appearance.mFoamTextureTiling, appearance.mFoamTextureContrast,
                appearance.mDetailNormalTiling, appearance.mDetailNormalStrength };
            surface.mArtScroll = { appearance.mTextureScroll, appearance.mFoamTextureStrength, 0.0f };
            surface.mArtTextures.z = ctx.GetSampler( coastInfo.mArtSampler );
            if ( const auto binding{ mArtBindings.find( plane.mEntity ) }; binding != mArtBindings.end() ) {
                if ( binding->second.mFoam.mHandle ) {
                    surface.mArtTextures.x = ctx.GetSRV( binding->second.mFoam );
                }
                if ( binding->second.mNormal.mHandle ) {
                    surface.mArtTextures.y = ctx.GetSRV( binding->second.mNormal );
                }
            }
            surface.mScreenSpace = { glm::clamp( appearance.mScreenTraceDistance, 1.0f, 500.0f ),
                glm::clamp( appearance.mScreenTraceThickness, .01f, 2.0f ) };
            const auto layerIndex{ mRefraction.GetLayerIndex( surface.mWorld ) };
            if ( const auto *refraction{ b.TryGet<WaterRefractionInfo>() }; !plane.mIsRiver && appearance.mScreenSpaceRefractionEnabled &&
                refraction && layerIndex < refraction->mLayers.size() ) {
                const auto &layer{ refraction->mLayers[layerIndex] };
                surface.mRefractionTextures = { ctx.GetSRV( layer.mColor ), ctx.GetSRV( layer.mDepth ) };
            }
            if ( const auto *atmosphere{ b.TryGet<AtmosphereModuleInfo>() }; atmosphere && atmosphere->mAerialRadiance.mHandle != 0 ) {
                surface.mAirResources = { ctx.GetSRV( atmosphere->mAerialRadiance ),
                    ctx.GetSRV( atmosphere->mAerialTransmittance ), ctx.GetSampler( atmosphere->mSampler ), 0 };
            }
            const auto cameraPosition{ mCamera ? mCamera->GetPosition() : core::float3{} };
            const auto *river{ plane.mIsRiver ? &mScene->GetRegistry().get<scene::RiverComponent>( plane.mEntity ) : nullptr };

            if ( river ) {
                // Each pixel puts the river's level where it is; this one is for the lens.
                const auto &course{ *mScene->GetRegistry().get<scene::RiverState>( plane.mEntity ).mCourse };
                const auto place{ course.Find( cameraPosition ) };
                surface.mWorld = glm::translate( core::float4x4{ 1.0f }, core::float3{ 0.0f, place ? place->mSection.mPosition.y : kFarBelow, 0.0f } );
                surface.mGeometry.w |= kWaterRiver | ( place ? kWaterUnbounded : 0u );
                surface.mRiverGrid = { plane.mRiverRows, kRiverColumns, kNoWaterRecord, kNoWaterRecord };
                surface.mRiverLook = { river->GetSettings().mBankFoam, river->GetSettings().mRapidsFoam, course.GetLength(), 0.0f };

                // The planes its two ends are level with.
                const auto &sections{ course.GetSections() };

                for ( const int end: { 0, 1 } ) {
                    const auto &position{ end == 0 ? sections.front().mPosition : sections.back().mPosition };

                    for ( u32 other{}; other < mPlanes.size(); ++other ) {
                        const auto sample{ mPlanes[other].mIsRiver ? eastl::nullopt : scene::SampleWater( *mScene, mPlanes[other].mEntity, position ) };

                        if ( sample && glm::abs( sample->mPoint.y - position.y ) < kRiverJoinHeight ) {
                            surface.mRiverGrid[2 + end] = other;
                            break;
                        }
                    }
                }
            }

            surface.mWorldToLocal = glm::inverse( surface.mWorld );
            surface.mBounds = { plane.mIsRiver ? core::float2{ 0.0f } : water.GetPlaneDimensions(), glm::clamp( appearance.mMaximumDepth, .1f, 1000.0f ), 0.0f };
            surface.mScattering = { appearance.mUnderwaterScatteringEnabled ? glm::clamp( appearance.mScattering, core::float3{}, core::float3{ 1.0f } ) : core::float3{},
                glm::clamp( appearance.mAnisotropy, -.95f, .95f ) };
            surface.mCoast = { glm::clamp( appearance.mShoreFoamDepth, .01f, 10.0f ),
                glm::clamp( appearance.mShoreFoamAmount, 0.0f, 1.0f ), glm::clamp( appearance.mShoreWaveSpeed, 0.0f, 5.0f ), water.GetPlaneResolution().y + 1.0f };
            surface.mCaustics = { glm::clamp( appearance.mCausticsStrength, 0.0f, 2.0f ),
                glm::clamp( appearance.mCausticsScale, .01f, 4.0f ), glm::clamp( appearance.mCausticsDepth, .1f, 100.0f ), 0.0f };
            surface.mGeometry.w |= ( appearance.mShoreFoamEnabled ? 4u : 0u ) |
                                   ( appearance.mUnderwaterScatteringEnabled ? 8u : 0u ) | ( appearance.mCausticsEnabled ? 16u : 0u ) |
                                   ( appearance.mDepthBasedRefractionEnabled ? 32u : 0u ) | ( appearance.mInfiniteOcean && !river ? kWaterUnbounded : 0u ) |
                                   ( appearance.mWaveCausticsEnabled ? kWaterWaveCaustics : 0u ) |
                                   ( appearance.mScreenSpaceReflectionsEnabled ? kWaterScreenReflections : 0u ) |
                                   ( appearance.mScreenSpaceRefractionEnabled ? kWaterScreenRefraction : 0u ) |
                                   ( appearance.mAdaptiveGeometry ? kWaterAdaptiveGeometry : 0u ) |
                                   ( appearance.mDistantReflectionFiltering ? kWaterDistantReflectionFilter : 0u );
            surface.mDynamics = { appearance.mInteractionsEnabled ? glm::clamp( appearance.mRippleSpeed, .1f, 8.0f ) : 0.0f,
                glm::clamp( appearance.mRippleDamping, .05f, 8.0f ), glm::clamp( appearance.mFoamSpread, 0.0f, 2.0f ),
                glm::clamp( appearance.mFoamWaveAdvection, 0.0f, 2.0f ) };

            const auto *simulation{ mScene->GetRegistry().try_get<scene::WaterSimulationComponent>( plane.mEntity ) };
            // FFT differences are measured in ocean time. Convert orbital motion
            // to world seconds, including a zero flow when the ocean is paused.
            surface.mDynamics.w *= simulation ? simulation->GetTimeScale() : 0.0f;
            surface.mLook = { glm::clamp( appearance.mCrestLight, 0.0f, 10.0f ), glm::clamp( appearance.mUnderwaterBlend, 0.0f, 100.0f ),
                static_cast<f32>( water.GetDebugView() ), simulation && !river ? simulation->GetWaveHeight() : 0.0f };

            if ( simulation && simulation->GetType() == scene::WaterSimulationType::eFastFourierTransform ) {
                // Without a patch this frame ( world graph not run yet ), no cascade is sampled.
                const auto settings{ mWater->ResolveFftSettings( plane.mEntity, simulation->GetCurrentSettings() ) };
                const auto firstPatch{ mWater->GetFirstPatch( plane.mEntity ) };
                surface.mGeometry.w |= settings.mFoamGrowth > 0.0f ? kWaterSeaFoam : 0u;
                surface.mSimulation.z = as<u32>( scene::WaterSimulationType::eFastFourierTransform );
                surface.mSimulation.w = firstPatch == WaterWorld::kInvalidPatch ? 0 : firstPatch * kWaterFftSampleCount;
                surface.mFft.w = firstPatch == WaterWorld::kInvalidPatch ? 0.0f : as<f32>( settings.mCascadeCount );

                for ( u32 cascade{}; cascade < settings.mCascadeCount; ++cascade ) {
                    surface.mFft[cascade] = 1.0f / GetWaterSpectrumBand( settings, cascade ).mPatchLength;
                }
            }
            else if ( simulation ) {
                const auto count{ static_cast<core::u32>( simulation->GetWaveCount() ) };
                surface.mSimulation = { static_cast<core::u32>( waves.size() ), count, static_cast<core::u32>( simulation->GetType() ), 0 };

                for ( const auto &wave: simulation->GetWaves() ) {
                    const float frequency{ glm::two_pi<float>() / wave.mWavelength };
                    // Q_i * k_i * A_i <= steepness / N, so the sum stays below
                    // one and Gerstner crests cannot fold over. Zero A stays flat.
                    const float horizontal{ glm::min( wave.mAmplitude, simulation->GetSteepness() / ( frequency * count ) ) };
                    const float phase{ static_cast<float>( std::remainder( wave.mPhaseOffset -
                                                                               static_cast<double>( frequency ) * wave.mSpeed * simulation->GetTime(),
                        glm::two_pi<double>() ) ) };
                    waves.push_back( { { wave.mDirection, wave.mAmplitude, frequency }, { phase, horizontal, 0.0f, 0.0f } } );
                }
            }

            surface.mBounds.w = static_cast<float>( glm::mod( mScene->GetTime().mPreviewTime, 3600.0 ) );
            // A metre-spaced patch follows the camera in whole cells. History is
            // reprojected in water coordinates so moving the view cannot drag foam.
            const core::float2 cell{ 1.0f / glm::length( core::float3{ surface.mWorld[0] } ),
                1.0f / glm::length( core::float3{ surface.mWorld[2] } ) };
            const auto localCamera{ surface.mWorldToLocal * core::float4{ mCamera ? mCamera->GetPosition() : core::float3{}, 1.0f } };
            // A monotone sinh distribution preserves finite edges and spends the
            // existing vertex budget near the camera without CPU mesh regeneration.
            const f32 focusRadius{ glm::clamp( appearance.mGeometryFocusRadius, 1.0f, 200.0f ) };
            surface.mGeometryLod = { localCamera.x, localCamera.z, cell * focusRadius };
            plane.mPatchCount = 0;

            if ( appearance.mQuadtreeGeometry && !appearance.mInfiniteOcean && !river ) {
                SelectPatches( plane, water, focusRadius * glm::min( cell.x, cell.y ), localCamera, patches );
                surface.mGeometry.w |= kWaterQuadtreeGeometry;
                surface.mGeometryLod = { localCamera.x, localCamera.z, 0.0f, localCamera.y };
                surface.mPatchRange = { core::as<core::u32>( patches.size() ) - plane.mPatchCount, plane.mPatchCount };
            }
            const core::float2 origin{ glm::floor( core::float2{ localCamera.x, localCamera.z } / cell ) * cell - cell * ( .5f * kWaterCoastSide ) };
            const auto time{ mScene->GetTime().mPreviewTime };
            const auto delta{ time - plane.mCoastTime };
            const auto oceanTime{ simulation ? simulation->GetTime() : time };
            const auto oceanDelta{ oceanTime - plane.mOceanTime };
            const bool reset{ !plane.mCoastInitialized || coastReplaced || historyReplaced ||
                              plane.mCoastWorld != surface.mWorld || delta < 0.0 || delta > .25 || oceanDelta < 0.0 ||
                              oceanDelta > .25 * glm::max( 1.0f, simulation ? simulation->GetTimeScale() : 1.0f ) };
            surface.mTerrainGrids = ctx.GetAddress( terrainInfo.mGrids );
            surface.mCoastField = ctx.GetAddress( coastInfo.mCoast );
            surface.mCoastHistory = ctx.GetAddress( coastInfo.mCoastHistory );
            surface.mCoastPatch = { origin, cell };
            surface.mCoastPrevious = { plane.mCoastOrigin, static_cast<core::f32>( glm::clamp( delta, 0.0, .25 ) ), reset ? 1.0f : 0.0f };
            core::float2 drift{};
            if ( simulation && simulation->GetType() == scene::WaterSimulationType::eFastFourierTransform ) {
                const auto angle{ glm::radians( mWater->ResolveFftSettings( plane.mEntity, simulation->GetCurrentSettings() ).mWindDirection ) };
                drift = { glm::cos( angle ), glm::sin( angle ) };
            }
            else if ( simulation && !simulation->GetWaves().empty() ) {
                drift = simulation->GetWaves().front().mDirection;
            }
            surface.mCoastSettings = { glm::clamp( appearance.mFoamLifetime, .1f, 30.0f ),
                glm::clamp( appearance.mWaveDepth, .1f, 100.0f ), drift };
            surface.mCoastRange = { core::as<core::u32>( surfaces.size() ) * kWaterCoastSide * kWaterCoastSide, kWaterCoastSide, 0, 0 };
            plane.mCoastSteps = glm::min( kWaterCoastMaximumSteps,
                glm::max( 1u, core::as<core::u32>( glm::ceil( surface.mCoastPrevious.z / kWaterCoastMaximumStep ) ) ) | 1u );
            surface.mInteractorRange.x = core::as<core::u32>( interactors.size() );

            if ( river ) {
                // The ripple field is level; a river has foam behind what stands in it instead.
                plane.mCoastSteps = 0;
                surface.mCoastField = {};
                surface.mCoastHistory = {};

                if ( appearance.mInteractionsEnabled ) {
                    for ( const auto entity: interactorOrder ) {
                        const auto &history{ mInteractorHistory.at( entity ) };
                        const auto &interaction{ mScene->GetRegistry().get<scene::WaterInteractorComponent>( entity ) };
                        const f32 radius{ glm::clamp( interaction.mRadius, .1f, 8.0f ) };
                        const auto sample{ scene::SampleWater( *mScene, plane.mEntity, history.mPosition ) };

                        if ( !sample || glm::abs( sample->mPoint.y - history.mPosition.y ) > radius ) {
                            continue;
                        }

                        interactors.push_back( {
                            .mPositionRadius = { history.mPosition, radius },
                            .mPreviousFoam = { 0.0f, 0.0f, glm::clamp( interaction.mFoamAmount, 0.0f, 1.0f ), 0.0f },
                        } );

                        if ( interactors.size() - surface.mInteractorRange.x == kWaterMaximumInteractors ) {
                            break;
                        }
                    }
                }
            }
            else if ( appearance.mInteractionsEnabled ) {
                // Keep the nearest contacts under the bounded GPU budget, with a
                // stable ID tie-break rather than unordered-map iteration order.
                for ( const auto entity: interactorOrder ) {
                    const auto &history{ mInteractorHistory.at( entity ) };
                    const auto &interaction{ mScene->GetRegistry().get<scene::WaterInteractorComponent>( entity ) };
                    const core::float3 centre{ surface.mWorldToLocal * core::float4{ history.mPosition, 1.0f } };
                    const float radius{ glm::clamp( interaction.mRadius, .1f, 8.0f ) };
                    const core::float2 localRadius{ radius * cell };
                    if ( centre.x < origin.x - localRadius.x || centre.z < origin.y - localRadius.y ||
                        centre.x > origin.x + cell.x * kWaterCoastSide + localRadius.x ||
                        centre.z > origin.y + cell.y * kWaterCoastSide + localRadius.y ||
                        glm::abs( centre.y * glm::length( core::float3{ surface.mWorld[1] } ) ) > radius + 8.0f ) {
                        continue;
                    }
                    const core::float3 velocity{ glm::dot( history.mVelocity, glm::normalize( core::float3{ surface.mWorld[0] } ) ),
                        glm::dot( history.mVelocity, glm::normalize( core::float3{ surface.mWorld[1] } ) ),
                        glm::dot( history.mVelocity, glm::normalize( core::float3{ surface.mWorld[2] } ) ) };
                    interactors.push_back( WaterInteractorGPU{
                        .mPositionRadius = { centre, radius },
                        .mVelocityStrength = { velocity, glm::clamp( interaction.mStrength, 0.0f, 10.0f ) },
                        .mPreviousFoam = { core::float2{ centre.x, centre.z } - core::float2{ velocity.x, velocity.z } * cell * surface.mCoastPrevious.z,
                            glm::clamp( interaction.mFoamAmount, 0.0f, 1.0f ), 0.0f },
                    } );
                    if ( interactors.size() - surface.mInteractorRange.x == kWaterMaximumInteractors ) {
                        break;
                    }
                }
            }
            surface.mInteractorRange.y = core::as<core::u32>( interactors.size() ) - surface.mInteractorRange.x;

            // Wake sources near this plane's rest surface, in its local frame.
            surface.mWakeRange.x = core::as<core::u32>( wakes.size() );

            if ( appearance.mInteractionsEnabled && !river ) {
                const auto verticalScale{ glm::length( core::float3{ surface.mWorld[1] } ) };

                for ( const auto &source: mWakeSources ) {
                    const core::float3 local{ surface.mWorldToLocal * core::float4{ source.mPosition, 1.0f } };

                    if ( glm::abs( local.y * verticalScale ) > source.mRadius + kWaterWakeSurfaceMargin ) {
                        continue;
                    }

                    wakes.push_back( WaterWakeGPU{
                        .mPositionAge = { local.x, local.z, core::as<f32>( time - source.mBirth ), source.mRadius },
                        .mStrength = { source.mStrength, 0.0f, 0.0f, 0.0f },
                    } );
                }
            }

            surface.mWakeRange.y = core::as<core::u32>( wakes.size() ) - surface.mWakeRange.x;
            plane.mWakeCount = surface.mWakeRange.y;
            // Only CommitSimulation advances history metadata after submission.
            plane.mPendingCoastOrigin = origin;
            plane.mPendingCoastWorld = surface.mWorld;
            plane.mPendingCoastTime = time;
            plane.mPendingOceanTime = oceanTime;
            surfaces.push_back( surface );
        }

        if ( !surfaces.empty() ) {
            const auto &info{ b.Get<WaterSimulationModuleInfo>() };

            ctx.EnsureBufferCapacity( info.mInteractors, interactors.size() * sizeof( WaterInteractorGPU ) );
            ctx.EnsureBufferCapacity( info.mPatches, patches.size() * sizeof( WaterPatchGPU ) );
            ctx.EnsureBufferCapacity( info.mWakeSources, wakes.size() * sizeof( WaterWakeGPU ) );
            ctx.EnsureBufferCapacity( info.mDryAreas, dryAreas.size() * sizeof( WaterDryAreaGPU ) );
            ctx.EnsureBufferCapacity( info.mWaves, waves.size() * sizeof( WaterWaveGPU ) );

            if ( !dryAreas.empty() ) {
                mUploads.Upload( info.mDryAreas, 0, dryAreas.data(), dryAreas.size() * sizeof( WaterDryAreaGPU ) );
            }

            for ( usize index{}; index < surfaces.size(); ++index ) {
                surfaces[index].mWaveField = ctx.GetAddress( info.mWaves );
                surfaces[index].mRiver = ctx.GetAddress( info.mRivers ) + mPlanes[index].mFirstRiverVertex * sizeof( RiverVertexGPU );
            }

            for ( auto &surface: surfaces ) {
                surface.mInteractors = ctx.GetAddress( info.mInteractors );
                surface.mPatches = ctx.GetAddress( info.mPatches );
                surface.mWakeSources = ctx.GetAddress( info.mWakeSources );
                surface.mWakeField = ctx.GetAddress( info.mWake );
                surface.mDisplacementField = ctx.GetAddress( info.mFftDisplacement );
                surface.mGradientField = ctx.GetAddress( info.mFftGradients );
                surface.mDryAreas = ctx.GetAddress( info.mDryAreas );
                surface.mDryRange.x = as<u32>( dryAreas.size() );
            }
            if ( !wakes.empty() ) {
                mUploads.Upload( info.mWakeSources, 0, wakes.data(), wakes.size() * sizeof( WaterWakeGPU ) );
            }
            if ( !patches.empty() ) {
                mUploads.Upload( info.mPatches, 0, patches.data(), patches.size() * sizeof( WaterPatchGPU ) );
            }
            if ( !interactors.empty() ) {
                mUploads.Upload( info.mInteractors, 0, interactors.data(), interactors.size() * sizeof( WaterInteractorGPU ) );
            }
            ctx.EnsureBufferCapacity( info.mSurfaces, surfaces.size() * sizeof( WaterSurfaceGPU ) );
            mUploads.Upload( info.mSurfaces, 0, surfaces.data(), surfaces.size() * sizeof( WaterSurfaceGPU ) );

            if ( !waves.empty() ) {
                mUploads.Upload( info.mWaves, 0, waves.data(), waves.size() * sizeof( WaterWaveGPU ) );
            }
        }
    }

    auto WaterSimulationModule::CanDrawActors( FrameGraph &graph ) const -> bool {
        const auto *info{ graph.TryGetData<WaterSimulationModuleInfo>() };
        return info && info->mSurfaces.mHandle && info->mPatches.mHandle;
    }

    auto WaterSimulationModule::SetActorShaders( FGPipelineDescription &pipeline ) const -> void {
        pipeline.PushShader( "WaterPlane_Vert.slang", FGStageType::eVertex )
            .PushShader( "WaterActor_Frag.slang", FGStageType::ePixel );
    }

    // What WaterPlane_Vert reads; the surface records hold the terrain, coast and wake addresses.
    auto WaterSimulationModule::DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void {
        const auto &water{ graph.GetData<WaterSimulationModuleInfo>() };
        const auto &terrain{ graph.GetData<TerrainModuleInfo>() };

        for ( const auto buffer: { water.mVertices, water.mIndices, water.mWaves, water.mSurfaces, water.mPatches, water.mFftDisplacement,
                  water.mCoast, water.mWake, water.mRivers, terrain.mGrids, terrain.mHeights, terrain.mHoles, graph.GetData<CameraModuleInfo>().mCameraData } ) {
            task.Reads( FGPipelineStage::eVertexShader, buffer );
        }
    }

    auto WaterSimulationModule::DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void {
        auto parameters{ GetSurfaceParameters( context, blackboard ) };

        for ( const auto &plane: mPlanes ) {
            parameters.mActor = mask.mGetValue( plane.mEntity );

            if ( parameters.mActor != 0 ) {
                DrawPlane( context, parameters, plane );
            }

            ++parameters.mSurface;
        }
    }
}// namespace mikoto::renderer
