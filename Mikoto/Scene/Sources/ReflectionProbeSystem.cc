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

#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <glm/ext/vector_int3_sized.hpp>
#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ReflectionProbes/ReflectionCaptureViews.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Systems/ReflectionProbeSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // A cube face spans 90 degrees.
    static constexpr core::f32 kFaceFieldOfView{ 90.0f };

    // The capture views' square resolutions, by ReflectionProbeResolution.
    static constexpr renderer::rhi::RenderResolution kCaptureResolutions[]{
        renderer::rhi::RenderResolution::eSquare128,
        renderer::rhi::RenderResolution::eSquare256,
        renderer::rhi::RenderResolution::eSquare512,
    };

    // Captures cast shadows from the smallest maps.
    static constexpr renderer::ShadowMapQuality kCaptureShadowQuality{ renderer::ShadowMapQuality::eLow };

    // Each face looks down one axis ( +X, -X, +Y, -Y, +Z, -Z ); the up vector only has to differ from it.
    static constexpr core::float3 kFaceForward[]{ { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static constexpr core::float3 kFaceUp[]{ { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };

    // Bakes: the folder beside the scene, and what their stamps are made of. The version changes with
    // the way probes are captured or filtered, so older files are baked again.
    static constexpr core::cstr kBakeFolderSuffix{ ".probes" };
    static constexpr core::u32 kBakeVersion{ 1 };
    static constexpr core::f64 kStampUnitsPerMetre{ 1000.0 };
    static constexpr core::u32 kMaxLoadsPerUpdate{ 4 };

    // A camera pose ( columns right, up, backward, position ) looking down @p forward from @p position.
    static auto GetFacePose( const core::float3 &position, core::u32 face ) -> core::float4x4 {
        const auto backward{ -kFaceForward[face] };
        const auto right{ glm::normalize( glm::cross( kFaceUp[face], backward ) ) };
        const auto up{ glm::cross( backward, right ) };

        return core::float4x4{ core::float4{ right, 0.0f }, core::float4{ up, 0.0f }, core::float4{ backward, 0.0f }, core::float4{ position, 1.0f } };
    }

    ReflectionProbeSystem::ReflectionProbeSystem() {
        // Captures draw the sky behind the scene: a camera's default look clears to a flat colour,
        // which the probes would then reflect in place of the sky.
        for ( auto &camera: mCameras ) {
            camera.SetLook( CameraLook{ .mClearFlags = CameraClearFlags::eSkybox } );
        }
    }

    ReflectionProbeSystem::~ReflectionProbeSystem() = default;

    auto ReflectionProbeSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::ePublish;
    }

    auto ReflectionProbeSystem::Detach( World & ) -> void {
        mProbes.clear();
        mQueue.clear();
        mJob.reset();
    }

    auto ReflectionProbeSystem::Queue( core::u64 probe ) -> void {
        auto &state{ mProbes[probe] };

        if ( !state.mQueued ) {
            state.mQueued = true;
            mQueue.push_back( probe );
        }
    }

    // The file is the actor's; its stamp says which settings and place it was baked with. The place is
    // absolute, in millimetres: the capture key's follows the world's origin.
    auto ReflectionProbeSystem::GetBakeFile( const World &world, core::u64 probe, const CaptureKey &key ) -> renderer::ReflectionProbeBakeFile {
        const auto &scene{ world.GetSourcePath() };

        if ( scene.IsEmpty() ) {
            return {};
        }

        auto folder{ scene.GetPathTyped<std::filesystem::path>() };
        folder.replace_filename( folder.filename().string() + kBakeFolderSuffix );
        const auto position{ glm::i64vec3{ glm::round( ( world.GetOrigin() + core::double3{ key.mPosition } ) * kStampUnitsPerMetre ) } };

        return {
            .mPath = filesystem::Path{ folder / ( std::to_string( probe ) + ".ktx2" ) },
            .mStamp = string::Format( "{} {} {} {} {} {} {}", kBakeVersion, GetReflectionProbeFaceSize( key.mResolution ),
                position.x, position.y, position.z, key.mNearPlane, key.mFarPlane ),
        };
    }

    auto ReflectionProbeSystem::LoadBake( World &world, core::u64 probe, const CaptureKey &key ) -> bool {
        const auto file{ GetBakeFile( world, probe, key ) };
        auto &probes{ world.GetRenderState()->GetReflectionProbes() };

        if ( !file.mPath.IsEmpty() && file.mPath.Exists() ) {
            const bool loaded{ probes.LoadBake( probe, GetReflectionProbeFaceSize( key.mResolution ), file ) };
            probes.SetBakeState( probe, loaded ? renderer::ReflectionProbeBakeState::eSaved : renderer::ReflectionProbeBakeState::eOutOfDate );
            return loaded;
        }

        probes.SetBakeState( probe, renderer::ReflectionProbeBakeState::eMissing );
        return false;
    }

    auto ReflectionProbeSystem::GetRenderer( World &world, ReflectionProbeResolution resolution, core::u32 slot ) -> renderer::ISceneRenderer * {
        auto *rendering{ renderer::RenderSystem::GetPtr() };
        auto *device{ rendering ? rendering->GetGpuDevice() : nullptr };

        // Captures need the frame graph backends.
        if ( !device || ( !device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eVulkan ) && !device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eD3D12 ) ) ) {
            return nullptr;
        }

        const auto index{ static_cast<core::usize>( resolution ) };
        auto &views{ world.GetRenderState()->GetReflectionCaptureViews() };

        if ( views.Contains( kCaptureResolutions[index], slot ) ) {
            return views.Acquire( kCaptureResolutions[index], slot );
        }

        auto view{ renderer::ISceneRenderer::Create()
            .SetName( "ReflectionProbeCapture" )
            .SetDevice( device )
            .SetRenderResolution( kCaptureResolutions[index] )
            .Build() };

        // Linear radiance straight from shading: no screen-space or temporal effect may carry
        // anything from one face to the next, and no post effect belongs in a reflection. A face
        // of at most 512 needs no large shadow maps, which a view keeps whatever its size.
        auto settings{ view->GetSettings() };
        settings.mResolution = kCaptureResolutions[index];
        settings.mSceneRadianceOutput = true;
        settings.mMultisampling = renderer::rhi::Multisampling::eMsaaX1;
        settings.mShadowQuality = kCaptureShadowQuality;
        settings.mScreenSpaceReflections.mEnabled = false;
        settings.mOcclusionCullingEnabled = false;
        settings.mRayTracing.mPathTracingEnabled = false;
        settings.mDenoiser.mEnabled = false;
        settings.mBloom.mEnabled = false;
        settings.mDepthOfFieldQuality = renderer::DepthOfFieldQuality::eOff;
        settings.mChromaticAberration.mEnabled = false;
        settings.mView = {};
        view->ApplySettings( settings );
        view->Initialize();

        views.Add( kCaptureResolutions[index], slot, eastl::move( view ) );
        return views.Acquire( kCaptureResolutions[index], slot );
    }

    auto ReflectionProbeSystem::CaptureFace( World &world, const CaptureJob &job, core::u32 slot ) -> bool {
        auto *view{ GetRenderer( world, job.mKey.mResolution, slot ) };

        if ( !view ) {
            return false;
        }

        auto &camera{ mCameras[slot] };
        const auto faceSize{ GetReflectionProbeFaceSize( job.mKey.mResolution ) };
        const auto size{ static_cast<core::f32>( faceSize ) };
        camera.SetViewportSize( size, size );
        camera.SetFieldOfView( kFaceFieldOfView );
        camera.SetClipPlanes( job.mKey.mNearPlane, job.mKey.mFarPlane );
        camera.SetRenderPose( GetFacePose( job.mKey.mPosition, job.mFace ) );

        auto &cubes{ world.GetRenderState()->GetReflectionProbes() };
        const auto target{ cubes.AcquireFaceTarget( faceSize, slot ) };

        view->PrepareView( {
            .mWorld = &world,
            .mCamera = &camera,
            .mRadianceTarget = target.mTexture,
            .mRadianceTargetInitialized = target.mInitialized,
            .mStaticActorsOnly = job.mSettings.mStaticOnly,
        } );
        view->Render();

        // A view whose graph is still being built has no image yet: the face is tried again.
        if ( !view->GetFinalImage() ) {
            return false;
        }

        cubes.SubmitFace( renderer::ReflectionProbeFace{
            .mProbe = job.mProbe,
            .mFace = job.mFace,
            .mSize = faceSize,
            .mViewProjection = camera.GetViewProjection(),
            .mImage = target.mTexture,
            .mSlot = slot,
            .mRefilterEachFace = job.mSettings.mTimeSlicing == ReflectionProbeTimeSlicing::eRefilterEachFace,
            .mBake = job.mFace + 1 == renderer::kReflectionProbeFaceCount ? job.mBake : eastl::nullopt,
        } );

        return true;
    }

    auto ReflectionProbeSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };
        const bool editing{ frame.mState == WorldState::eIdle };

        // The probes to capture, and their capture points this update.
        ankerl::unordered_dense::map<core::u64, CaptureKey> keys{};
        ankerl::unordered_dense::map<core::u64, CaptureSettings> settings{};
        eastl::vector<core::u64> live{};
        core::u32 loads{};

        for ( auto [entity, probe, transform, tag]: registry.view<ReflectionProbeComponent, TransformComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto id{ static_cast<core::u64>( tag.GetGuid() ) };
            const CaptureKey key{
                .mPosition = core::float3{ transform.GetWorldTransform() * core::float4{ probe.mCaptureOffset, 1.0f } },
                .mNearPlane = probe.mNearPlane,
                .mFarPlane = probe.mFarPlane,
                .mResolution = probe.mResolution,
            };

            live.push_back( id );
            keys.emplace( id, key );

            const bool realtime{ probe.mMode == ReflectionProbeMode::eRealtime };
            settings.emplace( id, CaptureSettings{
                .mTimeSlicing = realtime ? probe.mTimeSlicing : ReflectionProbeTimeSlicing::eIndividualFaces,
                .mStaticOnly = !realtime,
            } );

            auto &state{ mProbes[id] };
            const bool requested{ probe.mCaptureRequests != state.mRequests };
            const bool everyFrame{ probe.mMode == ReflectionProbeMode::eRealtime && probe.mRefresh == ReflectionProbeRefresh::eEveryFrame };
            const bool moved{ editing && state.mCaptured && *state.mCaptured != key };
            state.mRequests = probe.mCaptureRequests;

            if ( probe.mBakeRequests != state.mBakeRequests ) {
                state.mBakeRequests = probe.mBakeRequests;
                state.mBake = !realtime;
            }

            // A probe's file is read before anything is captured, a few per update.
            if ( !realtime && !requested && !state.mBake && ( !state.mCaptured || moved ) && state.mChecked != key ) {
                if ( loads == kMaxLoadsPerUpdate ) {
                    continue;
                }

                ++loads;
                state.mChecked = key;

                if ( LoadBake( world, id, key ) ) {
                    state.mCaptured = key;
                    continue;
                }

                // Out of the editor every baked probe should have its file.
                if ( !editing && !state.mCaptured ) {
                    MKT_CORE_LOGGER_WARN( "Reflection probe '{}' has no up-to-date bake: capturing it.", tag.GetTag() );
                }
            }

            if ( !state.mCaptured || requested || moved || everyFrame || state.mBake ) {
                Queue( id );
            }
        }

        // Probes that left the world: their queue entries, state and cubes go.
        std::erase_if( mProbes, [&]( const auto &entry ) {
            return !keys.contains( entry.first );
        } );
        eastl::erase_if( mQueue, [&]( core::u64 id ) {
            return !keys.contains( id );
        } );

        if ( mJob && !keys.contains( mJob->mProbe ) ) {
            mJob.reset();
        }

        if ( auto *probes{ world.GetRenderState()->FindReflectionProbes() } ) {
            probes->Retain( live );
        }

        if ( !mJob && mQueue.empty() ) {
            return;
        }

        // The previous face waits for the world graph, which reads it from the capture view's image.
        auto &cubes{ world.GetRenderState()->GetReflectionProbes() };

        if ( !cubes.CanSubmitFace() ) {
            return;
        }

        if ( !mJob ) {
            const auto id{ mQueue.front() };
            mQueue.pop_front();

            auto &state{ mProbes[id] };
            state.mQueued = false;
            state.mCaptured = keys[id];
            mJob = CaptureJob{ .mProbe = id, .mKey = keys[id], .mSettings = settings[id] };

            if ( state.mBake ) {
                state.mBake = false;

                if ( auto file{ GetBakeFile( world, id, keys[id] ) }; !file.mPath.IsEmpty() ) {
                    mJob->mBake = eastl::move( file );
                    cubes.SetBakeState( id, renderer::ReflectionProbeBakeState::eBaking );
                    state.mChecked.reset();
                }
            }
        }

        // Without time slicing every remaining face is captured now, each through its own view.
        const bool allFaces{ mJob->mSettings.mTimeSlicing == ReflectionProbeTimeSlicing::eNoTimeSlicing };

        do {
            if ( !CaptureFace( world, *mJob, allFaces ? mJob->mFace : 0 ) ) {
                break;
            }

            ++mJob->mFace;
        } while ( allFaces && mJob->mFace < renderer::kReflectionProbeFaceCount );

        if ( mJob->mFace == renderer::kReflectionProbeFaceCount ) {
            mJob.reset();
        }
    }
}// namespace mikoto::scene
