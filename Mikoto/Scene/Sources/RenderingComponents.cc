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

#include <EASTL/memory.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Utility.hh>

#include <Audio/AudioService.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/FileService.hh>

#include <Logging/Logger.hh>

#include <Material/PostProcessMaterial.hh>

#include <Math/Math.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // Gamma that leaves colour linear: captures feed materials, and the consuming view applies display gamma.
    static constexpr core::f32 kLinearGamma{ 1.0f };

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    struct TextureCaptureGuard {
        bool &mCapturing;

        ~TextureCaptureGuard() {
            mCapturing = false;
        }
    };

    struct TextureRenderComponent::Runtime {
        SceneCamera mCamera{};
        material::MaterialHandle mSource{};
        material::SurfaceMaterialHandle mMaterial{};
        rhi::TextureHandle mTexture{};
        eastl::unique_ptr<ISceneRenderer> mRenderer{};

        core::f64 mElapsed{};
        core::u64 mSourceRevision{};
        core::u64 mTextureRevision{};
        TextureRenderOutput mOutput{ TextureRenderOutput::eBaseColor };
        bool mCapturing{};
    };

    auto TextComponent::SetOutlineWidth( core::f32 width ) -> void {
        mOutlineWidth = glm::clamp( width, 0.0f, 0.125f );
    }

    auto TextComponent::GetOutlineWidth() const -> core::f32 {
        return mOutlineWidth;
    }

    auto TextComponent::SetOutlineColor( const core::float4 &color ) -> void {
        mOutlineColor = glm::clamp( color, core::float4{ 0 }, core::float4{ 1 } );
    }

    auto TextComponent::GetOutlineColor() const -> const core::float4 & {
        return mOutlineColor;
    }

    auto TextComponent::SetBackground( const core::float4 &color ) -> void {
        mBackground = glm::clamp( color, core::float4{ 0 }, core::float4{ 1 } );
    }

    auto TextComponent::GetBackground() const -> const core::float4 & {
        return mBackground;
    }

    auto TextComponent::SetBackgroundPadding( core::f32 pixels ) -> void {
        mBackgroundPadding = glm::clamp( pixels, 0.0f, kMaxBackgroundPadding );
    }

    auto TextComponent::GetBackgroundPadding() const -> core::f32 {
        return mBackgroundPadding;
    }

    MeshComponent::MeshComponent( asset::ModelHandle model, core::i32 meshIndex ) {
        SetMesh( eastl::move( model ), meshIndex );
    }

    auto MeshComponent::SetMesh( asset::ModelHandle model, core::i32 meshIndex ) -> void {
        if ( !model ) {
            return;
        }

        mModel = eastl::move( model );
        mMeshIndex = meshIndex;
        mPath = mModel->GetPath();
        mStreamingPinned = mModel->HasArmature();
        NotifyGeometryChanged();

        if ( HasMesh() && GetMesh()->GetRenderData() ) {
            mStreamingCenter = GetMesh()->GetRenderData()->GetSortCenter();
            mStreamingExtent = GetMesh()->GetRenderData()->GetBoundsExtent();
        }
    }

    auto MeshComponent::GetStreamingCenter() const -> const core::float3 & {
        return mStreamingCenter;
    }

    auto MeshComponent::GetStreamingExtent() const -> const core::float3 & {
        return mStreamingExtent;
    }

    auto MeshComponent::UpdateResidency( bool wanted ) -> void {
        if ( mStreamingPinned || mPath.IsEmpty() ) {
            return;
        }

        const auto now{ std::chrono::steady_clock::now() };

        if ( wanted ) {
            mLastResidentUse = now;

            if ( !mModel ) {
                if ( mResidencyRequest.GetState() == asset::AssetState::eUnloaded ) {
                    auto &assets{ asset::AssetRegistryService::Get() };
                    mResidencyRequest = assets->Load<asset::Model>( asset::AssetRef<asset::Model>{ mPath } );
                }

                if ( auto ready{ mResidencyRequest.GetIfReady() } ) {
                    // Restoring residency must not reapply imported transforms or
                    // replace materials edited while this entity was unloaded.
                    SetMesh( eastl::move( ready ), mMeshIndex );
                    mResidencyRequest = {};
                }
            }
        }
        else if ( now - mLastResidentUse >= std::chrono::seconds{ 10 } ) {
            mResidencyRequest = {};
            if ( mModel ) {
                mModel.Reset();
                NotifyGeometryChanged();
            }
        }
    }

    ParticleSimulatorComponent::ParticleSimulatorComponent() {
        SetEffect( asset::ParticleEffectHandle::New(
            eastl::vector<renderer::ParticleEmitterHandle>{ renderer::ParticleEmitterHandle::New() } ) );
    }

    auto ParticleSimulatorComponent::SetEffect( asset::ParticleEffectHandle effect ) -> void {
        eastl::vector<renderer::ParticleEmitterInstance> instances{};

        if ( effect ) {
            instances.reserve( effect->GetEmitters().size() );
            for ( const auto &emitter: effect->GetEmitters() ) {
                instances.emplace_back( emitter ).SetSimulationMode( mSimulationMode );
            }
        }

        mEffect = eastl::move( effect );
        mInstances = eastl::move( instances );
    }

    auto ParticleSimulatorComponent::SetEmitter( core::usize index, renderer::ParticleEmitterHandle emitter ) -> void {
        auto emitters{ mEffect->GetEmitters() };
        emitters.at( index ) = emitter;
        mEffect = asset::ParticleEffectHandle::New( eastl::move( emitters ) );
        mInstances[index].SetEmitter( eastl::move( emitter ) );
    }

    auto ParticleSimulatorComponent::SetSimulationMode( renderer::ParticleSimulationMode mode ) -> void {
        mSimulationMode = mode == renderer::ParticleSimulationMode::eGpu ? mode : renderer::ParticleSimulationMode::eCpu;
        for ( auto &instance: mInstances ) {
            instance.SetSimulationMode( mSimulationMode );
        }
    }

    auto ParticleSimulatorComponent::GetSimulationMode() const -> renderer::ParticleSimulationMode {
        return mSimulationMode;
    }

    auto ParticleSimulatorComponent::Update( core::f32 timeStep, const core::float4x4 &world, core::u64 seed ) -> void {
        for ( auto &instance: mInstances ) {
            instance.Update( timeStep, world, seed++ );
        }
    }

    auto ParticleSimulatorComponent::GetEffect() const -> const asset::ParticleEffectHandle & {
        return mEffect;
    }

    auto ParticleSimulatorComponent::GetInstances() -> eastl::span<renderer::ParticleEmitterInstance> {
        return { mInstances.data(), mInstances.size() };
    }

    auto ParticleSimulatorComponent::GetInstances() const -> eastl::span<const renderer::ParticleEmitterInstance> {
        return { mInstances.data(), mInstances.size() };
    }

    CanvasComponent::CanvasComponent( const scene::Camera *camera ) {
        mCanvas.SetCamera( camera );
    }

    auto CanvasComponent::GetCanvas() -> renderer::Canvas & {
        return mCanvas;
    }

    auto CanvasComponent::GetCanvas() const -> const renderer::Canvas & {
        return mCanvas;
    }

    MaterialComponent::MaterialComponent( material::MaterialHandle mat, bool isInternal )
        : mIsInternalMaterial{ isInternal } {
        MKT_BEGIN_PROFILER();
        // Set material does some necessary validations
        SetMaterial( mat );
    }

    auto MaterialComponent::HasMaterial() const -> bool {
        return !mMaterial.IsEmpty();
    }

    auto MaterialComponent::GetMaterial() const -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        return mMaterial;
    }

    auto MaterialComponent::GetMaterialReference() const -> const material::MaterialHandle & {
        return mMaterial;
    }

    auto MaterialComponent::IsInternal() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsInternalMaterial;
    }

    auto MaterialComponent::SetIsInternal( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mIsInternalMaterial = value;
    }

    auto MaterialComponent::SetMaterial( material::MaterialHandle mat ) -> void {
        MKT_BEGIN_PROFILER();
        // Needs to be a surface material and not null
        material::SurfaceMaterial *pMaterial{ dynamic_cast<material::SurfaceMaterial *>( mat.GetPtr() ) };

        if ( !pMaterial ) {
            return;
        }

        if ( mMaterial != mat ) {
            mMaterial = mat;
            NotifyGeometryChanged();
        }
    }

    TextureRenderComponent::TextureRenderComponent() = default;

    // Entity copies retain authored settings and create independent GPU state on first use.
    TextureRenderComponent::TextureRenderComponent( const TextureRenderComponent &other )
        : mCamera{ other.mCamera },
          mCameraEntityID{ other.mCameraEntityID },
          mResolution{ other.mResolution },
          mRenderRate{ other.mRenderRate },
          mRenderPath{ other.mRenderPath },
          mRenderOutput{ other.mRenderOutput } {
    }

    TextureRenderComponent::TextureRenderComponent( TextureRenderComponent &&other ) noexcept = default;

    auto TextureRenderComponent::operator=( TextureRenderComponent &&other ) noexcept -> TextureRenderComponent & = default;

    auto TextureRenderComponent::operator=( const TextureRenderComponent &other ) -> TextureRenderComponent & {
        if ( this != &other ) {
            *this = TextureRenderComponent{ other };
        }

        return *this;
    }

    TextureRenderComponent::~TextureRenderComponent() = default;

    auto TextureRenderComponent::SetRenderRate( TextureRenderRate rate ) -> void {
        mCaptureDirty |= mRenderRate != rate;
        mRenderRate = rate;
    }

    auto TextureRenderComponent::SetRenderPath( TextureRenderPath path ) -> void {
        mCaptureDirty |= mRenderPath != path;
        mRenderPath = path;
    }

    auto TextureRenderComponent::SetRenderOutput( TextureRenderOutput output ) -> void {
        mCaptureDirty |= mRenderOutput != output;
        mRenderOutput = output;
    }

    auto TextureRenderComponent::SetCamera( const Camera *camera, core::u64 entityID ) -> void {
        mCaptureDirty |= mCamera != camera || mCameraEntityID != entityID;
        mCamera = camera;
        mCameraEntityID = entityID;
    }

    auto TextureRenderComponent::SetResolution( renderer::rhi::RenderResolution resolution ) -> void {
        mCaptureDirty |= mResolution != resolution;
        mResolution = resolution;
    }

    auto TextureRenderComponent::GetRenderer() -> renderer::ISceneRenderer * {
        return mRuntime ? mRuntime->mRenderer.get() : nullptr;
    }

    auto TextureRenderComponent::PrepareMaterial( const material::MaterialHandle &source ) -> void {
        // Use a rendering-only material clone: authored assets remain shared.
        // Viewport-texture reference: https://docs.godotengine.org/en/stable/tutorials/shaders/using_viewport_as_texture.html
        const auto *physical{ dynamic_cast<const material::SurfaceMaterial *>( source.GetPtr() ) };
        if ( !physical ) {
            if ( mRuntime ) {
                mRuntime->mSource.Reset();
                mRuntime->mMaterial.Reset();
            }
            return;
        }

        if ( !mRuntime ) {
            mRuntime = eastl::make_unique<Runtime>();
        }

        auto &runtime{ *mRuntime };

        if ( !runtime.mMaterial || runtime.mSource.GetPtr() != physical || runtime.mSourceRevision != physical->GetRevision() ||
             runtime.mOutput != mRenderOutput ) {
            mCaptureDirty = true;
            runtime.mSource = source;
            runtime.mSourceRevision = physical->GetRevision();
            runtime.mOutput = mRenderOutput;
            runtime.mMaterial = material::SurfaceMaterialHandle::New( *physical );

            if ( mRenderOutput == TextureRenderOutput::eEmissive ) {
                // The map shows as it is: white emission of shader radiance one.
                auto parameters{ runtime.mMaterial->GetOpenPbr() };
                parameters.mEmission.mColor = core::float3{ 1.0f };
                parameters.mEmission.mLuminance = renderer::ShaderToLuminance( 1.0f );
                runtime.mMaterial->SetOpenPbr( parameters );
            }
        }

        if ( !runtime.mTexture ) {
            return;
        }

        const auto map{ mRenderOutput == TextureRenderOutput::eEmissive ? material::MapType::eEmission : material::MapType::eBaseColor };
        runtime.mMaterial->SetTexture( map, runtime.mTexture );
        runtime.mMaterial->UseTexture( map );
    }

    auto TextureRenderComponent::Update(
        World &scene, const CameraComponent &camera,
        const core::float4x4 &cameraWorld,
        const material::MaterialHandle &source,
        core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        auto *rendering{ RenderSystem::GetPtr() };
        auto *device{ rendering ? rendering->GetGpuDevice() : nullptr };

        if ( !mCamera || !device || ( !device->IsGraphicsApi( rhi::GraphicsAPI::eVulkan ) && !device->IsGraphicsApi( rhi::GraphicsAPI::eD3D12 ) ) ) {
            return;
        }

        PrepareMaterial( source );

        if ( !mRuntime ) {
            mRuntime = eastl::make_unique<Runtime>();
        }

        auto &runtime{ *mRuntime };
        const core::f64 interval{ 1.0 / ( mRenderRate == TextureRenderRate::e120FPS ? 120.0 : mRenderRate == TextureRenderRate::e60FPS ? 60.0
                                                                                                                                       : 30.0 ) };
        runtime.mElapsed += glm::max( core::f64{ timeStep }, 0.0 );

        // Like a SubViewport, a capture renders an additional view without ticking its world again.
        // Reference: https://docs.godotengine.org/en/stable/classes/class_subviewport.html
        if ( !mCaptureDirty && runtime.mElapsed < interval ) {
            return;
        }

        if ( !runtime.mRenderer ) {
            runtime.mRenderer = ISceneRenderer::Create()
                                    .SetName( "TextureRenderer" )
                                    .SetDevice( device )
                                    .SetRenderResolution( mResolution )
                                    .Build();
        }

        auto &renderer{ *runtime.mRenderer };
        auto settings{ renderer.GetSettings() };
        settings.mResolution = mResolution;
        settings.mRayTracing.mPathTracingEnabled = mRenderPath == TextureRenderPath::ePathTracing;
        settings.mView = {};
        renderer.ApplySettings( settings );

        if ( !renderer.IsRenderAvailable() ) {
            renderer.Initialize();
        }

        // Copy the lens through Camera, preserving SceneCamera's intrusive reference counter.
        // This follows EditorLayer::UpdateGameCamera; the receiver's transform is unrelated.
        static_cast<Camera &>( runtime.mCamera ) = camera.GetCamera();
        runtime.mCamera.SetVignetteSettings( camera.GetCamera().GetVignetteSettings() );
        runtime.mCamera.SetFilmGrainSettings( camera.GetCamera().GetFilmGrainSettings() );
        runtime.mCamera.SetAutoExposureSettings( camera.GetCamera().GetAutoExposureSettings() );

        const auto dimensions{ rhi::InferDimensions( mResolution ) };
        runtime.mCamera.SetViewportSize( dimensions.first, dimensions.second );
        runtime.mCamera.SetRenderPose( Camera::ExtractRenderPose( cameraWorld ) );

        // Material sampling expects linear values; the consuming view applies display gamma.
        auto look{ runtime.mCamera.GetLook() };
        look.mGamma = kLinearGamma;
        runtime.mCamera.SetLook( look );

        // The receiving surface uses its authored material in its own capture. Sampling this
        // renderer's output while writing it would create an attachment feedback loop.
        runtime.mCapturing = true;
        const TextureCaptureGuard capture{ runtime.mCapturing };
        renderer.PrepareView( { .mWorld = &scene, .mCamera = &runtime.mCamera } );
        renderer.Render();
        runtime.mTexture = renderer.GetFinalImage();

        if ( !runtime.mTexture ) {
            return;
        }

        ++runtime.mTextureRevision;
        runtime.mElapsed = std::fmod( runtime.mElapsed, interval );
        mCaptureDirty = false;

        PrepareMaterial( source );
    }

    auto TextureRenderComponent::GetRenderRate() const -> TextureRenderRate {
        return mRenderRate;
    }

    auto TextureRenderComponent::GetRenderPath() const -> TextureRenderPath {
        return mRenderPath;
    }

    auto TextureRenderComponent::GetCamera() const -> const Camera * {
        return mCamera;
    }

    auto TextureRenderComponent::GetCameraEntityID() const -> core::u64 {
        return mCameraEntityID;
    }

    auto TextureRenderComponent::GetRenderOutput() const -> TextureRenderOutput {
        return mRenderOutput;
    }

    auto TextureRenderComponent::GetMaterial() const -> material::MaterialHandle {
        if ( mCamera && mRuntime ) {
            return mRuntime->mMaterial;
        }

        return {};
    }

    auto TextureRenderComponent::GetViewMaterial() const -> material::MaterialHandle {
        return mRuntime && mRuntime->mCapturing ? material::MaterialHandle{} : GetMaterial();
    }

    auto TextureRenderComponent::GetTexture() const -> renderer::rhi::TextureHandle {
        return mRuntime ? mRuntime->mTexture : rhi::TextureHandle{};
    }

    auto TextureRenderComponent::GetTextureRevision() const -> core::u64 {
        return mRuntime && !mRuntime->mCapturing ? mRuntime->mTextureRevision : 0;
    }

    auto TextureRenderComponent::GetResolution() const -> renderer::rhi::RenderResolution {
        return mResolution;
    }

    // The look belongs to the camera, so whoever copies the camera also gets its look.
    template<typename Edit>
    static auto EditCameraLook( core::Ref<SceneCamera> &camera, Edit &&edit ) -> void {
        if ( camera ) {
            auto look{ camera->GetLook() };
            edit( look );
            camera->SetLook( look );
        }
    }

    static auto GetCameraLook( const core::Ref<SceneCamera> &camera ) -> CameraLook {
        return camera ? camera->GetLook() : CameraLook{};
    }

    auto CameraComponent::SetClearFlags( CameraClearFlags bg ) -> void {
        MKT_BEGIN_PROFILER();
        EditCameraLook( mCamera, [bg]( CameraLook &look ) { look.mClearFlags = bg; } );
    }

    auto CameraComponent::GetClearFlags() const -> CameraClearFlags {
        MKT_BEGIN_PROFILER();
        return GetCameraLook( mCamera ).mClearFlags;
    }

    auto CameraComponent::SetClearColor( const renderer::rhi::Color &color ) -> void {
        MKT_BEGIN_PROFILER();
        EditCameraLook( mCamera, [&color]( CameraLook &look ) { look.mClearColor = core::float4{ color }; } );
    }

    auto CameraComponent::GetClearColor() const -> renderer::rhi::Color {
        MKT_BEGIN_PROFILER();
        return renderer::rhi::Color{ GetCameraLook( mCamera ).mClearColor };
    }

    auto CameraComponent::SetMainCamera( bool main ) -> void {
        MKT_BEGIN_PROFILER();
        mMainCam = main;
    }

    auto CameraComponent::IsMainCamera() const -> bool {
        MKT_BEGIN_PROFILER();
        return mMainCam;
    }

    CameraComponent::CameraComponent( platform::IWindow *window ) {
        MKT_BEGIN_PROFILER();
        SceneCameraDescription cameraDescription{
            .mFov = 45.0f,
            .mNearPlane = 0.1f,
            .mFarPlane = 3000.0f,
            .mWindow = window
        };

        if ( window ) {
            cameraDescription.SetAspectRatio( core::as<core::f32>( window->GetWidth() ), core::as<core::f32>( window->GetHeight() ) );
        }

        mCamera = core::Ref<SceneCamera>::New( cameraDescription );
        mCamera->SetAutoExposureSettings( kCameraAutoExposure );

        if ( window ) {
            mCamera->SetViewportSize( core::as<core::f32>( window->GetWidth() ), core::as<core::f32>( window->GetHeight() ) );
        }
    }

    auto CameraComponent::HasCamera() const -> bool {
        MKT_BEGIN_PROFILER();
        return mCamera != nullptr;
    }

    auto CameraComponent::GetCamera() -> SceneCamera & {
        MKT_BEGIN_PROFILER();
        return *mCamera;
    }

    auto CameraComponent::GetCamera() const -> const SceneCamera & {
        MKT_BEGIN_PROFILER();
        return *mCamera;
    }

    auto CameraComponent::IsAspectRatioFixed() const -> bool {
        MKT_BEGIN_PROFILER();
        return mFixedAspectRatio;
    }

    auto CameraComponent::SetGamma( float gamma ) -> void {
        MKT_BEGIN_PROFILER();
        EditCameraLook( mCamera, [gamma]( CameraLook &look ) { look.mGamma = gamma; } );
    }

    auto CameraComponent::SetSkyboxBlur( float value ) -> void {
        MKT_BEGIN_PROFILER();
        EditCameraLook( mCamera, [value]( CameraLook &look ) { look.mSkyboxBlur = math::Clamp( value, 0.0f, 1.0f ); } );
    }

    auto CameraComponent::SetExposure( float exposure ) -> void {
        MKT_BEGIN_PROFILER();
        EditCameraLook( mCamera, [exposure]( CameraLook &look ) { look.mExposure = exposure; } );
    }

    auto CameraComponent::GetGamma() const -> float {
        MKT_BEGIN_PROFILER();
        return GetCameraLook( mCamera ).mGamma;
    }

    auto CameraComponent::GetExposure() const -> float {
        MKT_BEGIN_PROFILER();
        return GetCameraLook( mCamera ).mExposure;
    }

    auto CameraComponent::GetSkyboxBlur() const -> float {
        MKT_BEGIN_PROFILER();
        return GetCameraLook( mCamera ).mSkyboxBlur;
    }

    auto CameraComponent::SetFixedAspectRatio( const bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mFixedAspectRatio = value;
    }

    auto CameraComponent::OnViewportResize( core::f32 width, core::f32 height ) -> void {
        MKT_BEGIN_PROFILER();
        // Both editor resize and runtime camera selection must honor this flag.
        if ( mCamera && !mFixedAspectRatio ) {
            mCamera->SetViewportSize( width, height );
        }
    }

    auto MeshComponent::GetMeshIndex() const -> core::i32 {
        MKT_BEGIN_PROFILER();
        return mMeshIndex;
    }

    auto MeshComponent::GetModelPath() const -> const filesystem::Path & {
        MKT_BEGIN_PROFILER();
        return mModel.IsEmpty() ? mPath : mModel->GetPath();
    }

    auto MeshComponent::HasMesh() const -> bool {
        return !mModel.IsEmpty() && mMeshIndex >= 0 && static_cast<core::usize>( mMeshIndex ) < mModel->GetMeshNodeCount();
    }

    auto MeshComponent::GetMesh() const -> const asset::MeshNode * {
        if ( !HasMesh() ) {
            return nullptr;
        }

        return std::addressof( mModel->GetMeshNode( static_cast<core::u32>( mMeshIndex ) ) );
    }

    auto MeshComponent::GetMesh() -> asset::MeshNode * {
        if ( !HasMesh() ) {
            return nullptr;
        }

        return std::addressof( mModel->GetMeshNode( static_cast<core::u32>( mMeshIndex ) ) );
    }

    auto MeshComponent::GetModel() -> asset::ModelHandle {
        return mModel;
    }

    auto MeshComponent::GetModel() const -> asset::ModelHandle {
        return mModel;
    }

    auto MeshComponent::GetName() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return GetModelPath().GetFilename();
    }

    auto MeshComponent::IsSkinned() const -> bool {
        MKT_BEGIN_PROFILER();
        return mModel && mModel->IsSkinned();
    }

    auto MeshComponent::HasArmature() const -> bool {
        MKT_BEGIN_PROFILER();
        return mModel && mModel->HasArmature();
    }

    auto MeshComponent::SetAnimator( core::u64 id ) -> void {
        MKT_BEGIN_PROFILER();
        mAnimatorID = id;
    }

    auto MeshComponent::SetDecalLayers( core::u32 layers ) -> void {
        if ( layers != mDecalLayers ) {
            mDecalLayers = layers;
            NotifyGeometryChanged( false );
        }
    }

    auto MeshComponent::GetDecalLayers() const -> core::u32 {
        return mDecalLayers;
    }

    auto MeshComponent::SetDecalMeshMode( DecalMeshMode mode ) -> void {
        if ( mode != mDecalMeshMode ) {
            mDecalMeshMode = mode;
            NotifyGeometryChanged( false );
        }
    }

    auto MeshComponent::GetDecalMeshMode() const -> DecalMeshMode {
        return mDecalMeshMode;
    }

    auto MeshComponent::IsDecalMesh() const -> bool {
        return mDecalMeshMode != DecalMeshMode::eNone;
    }

    auto MeshComponent::SetDecalMeshChannels( core::u32 channels ) -> void {
        channels &= kDecalChannelAll;

        if ( channels != mDecalMeshChannels ) {
            mDecalMeshChannels = channels;
            NotifyGeometryChanged( false );
        }
    }

    auto MeshComponent::GetDecalMeshChannels() const -> core::u32 {
        return mDecalMeshChannels;
    }

    auto MeshComponent::HasAnimations() const -> bool {
        MKT_BEGIN_PROFILER();
        return mModel && mModel->HasAnimations();
    }

    LightComponent::LightComponent( renderer::LightType type )
        : mType{ type } {
    }

    auto LightComponent::IsTypeActive( const renderer::LightType type ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mType == type;
    }

    auto LightComponent::GetActiveType() const -> renderer::LightType {
        MKT_BEGIN_PROFILER();
        return mType;
    }

    auto LightComponent::SetActiveType( const renderer::LightType type ) -> void {
        MKT_BEGIN_PROFILER();
        mType = type;
    }

    TextComponent::TextComponent( eastl::string_view textContent, float size, float spacing, bool isWorld )
        : mTextContent{ textContent }, mStringContent{ textContent }, mIsWorldText{ isWorld } {
        MKT_BEGIN_PROFILER();
        SetSize( size );
        SetSpacing( spacing );
    }

    auto TextComponent::SetFont( renderer::FontHandle font ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !font.IsEmpty() ) {
            mFont = font;
        }
    }

    auto TextComponent::HasFont() const -> bool {
        MKT_BEGIN_PROFILER();
        return !mFont.IsEmpty();
    }

    auto TextComponent::SetCamera( const Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();

        if ( camera != nullptr ) {
            mCamera = camera;
        }
    }

    auto TextComponent::SetIsWorldText( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mIsWorldText = value;
    }

    auto TextComponent::IsWorldText() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsWorldText;
    }

    auto TextComponent::GetCamera() const -> const Camera * {
        MKT_BEGIN_PROFILER();
        return mCamera;
    }

    auto TextComponent::GetFont() const -> const renderer::Font * {
        MKT_BEGIN_PROFILER();
        return mFont.GetPtr();
    }

    auto TextComponent::GetFontHandle() const -> renderer::FontHandle {
        MKT_BEGIN_PROFILER();
        return mFont;
    }

    auto TextComponent::GetColor() const -> const core::float4 & {
        MKT_BEGIN_PROFILER();
        return mColor;
    }

    auto TextComponent::SetMaterial( core::Ref<material::TextMaterial> material ) -> void {
        mMaterial = eastl::move( material );
    }

    auto TextComponent::GetMaterial() const -> core::Ref<material::TextMaterial> {
        return mMaterial;
    }

    auto TextComponent::GetRenderColor() const -> core::float4 {
        return mMaterial ? mMaterial->Evaluate( mColor ) : mColor;
    }

    auto TextComponent::GetSize() const -> float {
        MKT_BEGIN_PROFILER();
        return GetSize( mIsWorldText );
    }

    auto TextComponent::GetSpacing() const -> float {
        MKT_BEGIN_PROFILER();
        return GetSpacing( mIsWorldText );
    }

    auto TextComponent::GetSize( bool world ) const -> float {
        MKT_BEGIN_PROFILER();
        return world ? mWorldSize : mScreenSize;
    }

    auto TextComponent::GetSpacing( bool world ) const -> float {
        MKT_BEGIN_PROFILER();
        return world ? mWorldSpacing : mScreenSpacing;
    }

    auto TextComponent::GetScreenPlacement() -> text::ScreenPlacement & {
        MKT_BEGIN_PROFILER();
        return mScreenPlacement;
    }

    auto TextComponent::GetScreenPlacement() const -> const text::ScreenPlacement & {
        MKT_BEGIN_PROFILER();
        return mScreenPlacement;
    }

    auto TextComponent::GetLineSpacing() const -> float {
        MKT_BEGIN_PROFILER();
        return mLineSpacing;
    }

    auto TextComponent::GetAlignment() const -> TextAlignment {
        MKT_BEGIN_PROFILER();
        return mAlignment;
    }

    auto TextComponent::GetBackend() const -> TextBackend {
        MKT_BEGIN_PROFILER();
        return mBackend;
    }

    auto TextComponent::SetBackend( TextBackend value ) -> void {
        MKT_BEGIN_PROFILER();
        mBackend = value;
    }

    auto TextComponent::SetAlignment( TextAlignment value ) -> void {
        MKT_BEGIN_PROFILER();
        mAlignment = value;
    }

    auto TextComponent::SetLineSpacing( float value ) -> void {
        MKT_BEGIN_PROFILER();

        if ( value > 0.0f ) {
            mLineSpacing = value;
        }
    }

    auto TextComponent::GetContents() const -> const eastl::string & {
        MKT_BEGIN_PROFILER();
        return mTextContent;
    }

    auto TextComponent::GetUnicodeContents() const -> const text::UnicodeString & {
        MKT_BEGIN_PROFILER();
        return mStringContent;
    }

    auto TextComponent::GetMinLetterSpacing() -> float {
        MKT_BEGIN_PROFILER();
        return 0.0f;
    }

    auto TextComponent::GetMaxLetterSpacing() -> float {
        MKT_BEGIN_PROFILER();
        return 1000.0f;
    }

    auto TextComponent::GetMinLetterSize() -> float {
        MKT_BEGIN_PROFILER();
        return 1.0f;
    }

    auto TextComponent::GetMaxLetterSize() -> float {
        MKT_BEGIN_PROFILER();
        return 10000.0f;
    }

    auto TextComponent::SetSize( float value ) -> void {
        MKT_BEGIN_PROFILER();
        SetSize( value, mIsWorldText );
    }

    auto TextComponent::SetSize( const float value, bool world ) -> void {
        MKT_BEGIN_PROFILER();

        if ( value > 0.0f ) {
            ( world ? mWorldSize : mScreenSize ) = value;
        }
    }

    auto TextComponent::SetSpacing( float value ) -> void {
        MKT_BEGIN_PROFILER();
        SetSpacing( value, mIsWorldText );
    }

    auto TextComponent::SetSpacing( const float value, bool world ) -> void {
        MKT_BEGIN_PROFILER();
        ( world ? mWorldSpacing : mScreenSpacing ) = value;
    }

    auto TextComponent::SetContents( const eastl::string_view content ) -> void {
        MKT_BEGIN_PROFILER();

        if ( content == mTextContent ) {
            return;
        }

        mTextContent = content;
        mStringContent.AssignUtf8( mTextContent );
    }

    PostProcessVolumeComponent::PostProcessVolumeComponent( material::MaterialHandle material ) {
        SetMaterial( material ? eastl::move( material ) : core::Ref<material::PostProcessMaterial>::New().As<material::IMaterial>() );
    }

    auto PostProcessVolumeComponent::SetSettings( const PostProcessVolumeSettings &settings ) -> void {
        mSettings = settings;
        SanitizePostProcessVolume( mSettings );
    }

    auto PostProcessVolumeComponent::SetMaterial( material::MaterialHandle material ) -> void {
        if ( material && !dynamic_cast<material::PostProcessMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_INVALID_ARGUMENT( "Post-process volumes require a post-process material." );
        }
        mMaterial = eastl::move( material );
    }

    auto PostProcessVolumeComponent::SetSceneMaterialEntityID( core::u64 entityID ) -> void {
        mSceneMaterialEntityID = entityID;
    }

    auto PostProcessVolumeComponent::GetSettings() const -> const PostProcessVolumeSettings & {
        return mSettings;
    }

    auto PostProcessVolumeComponent::GetMaterial() const -> material::MaterialHandle {
        return mMaterial;
    }

    auto PostProcessVolumeComponent::GetSceneMaterialEntityID() const -> core::u64 {
        return mSceneMaterialEntityID;
    }

    PostProcessMaterialComponent::PostProcessMaterialComponent( material::MaterialHandle material ) {
        if ( !material.IsEmpty() ) {
            mMaterial = eastl::move( material );
        }
        else {
            mMaterial = core::Ref<material::PostProcessMaterial>::New();
        }
    }

    auto PostProcessMaterialComponent::SetMaterial( material::MaterialHandle material ) -> void {
        if ( !dynamic_cast<material::PostProcessMaterial *>( material.GetPtr() ) ) {
            return;
        }

        mMaterial = eastl::move( material );
    }

    auto PostProcessMaterialComponent::GetMaterial() const -> material::MaterialHandle {
        return mMaterial;
    }

    auto PostProcessMaterialComponent::SetCameraEntityID( core::u64 id ) -> void {
        mCameraEntityID = id;
    }

    auto PostProcessMaterialComponent::GetCameraEntityID() const -> core::u64 {
        return mCameraEntityID;
    }

    auto SkyLightComponent::SetEnabled( bool enabled ) -> void {
        mEnabled = enabled;
    }

    auto SkyLightComponent::IsEnabled() const -> bool {
        return mEnabled;
    }

    auto SkyLightComponent::SetSource( SkyLightSource source ) -> void {
        mSource = source == SkyLightSource::eEnvironmentMap ? source : SkyLightSource::eAtmosphere;
    }

    auto SkyLightComponent::GetSource() const -> SkyLightSource {
        return mSource;
    }

    auto SkyLightComponent::SetIntensity( core::f32 intensity ) -> void {
        mIntensity = glm::clamp( intensity, 0.0f, 100.0f );
    }

    auto SkyLightComponent::GetIntensity() const -> core::f32 {
        return mIntensity;
    }

    auto SkyLightComponent::SetOcclusionEnabled( bool enabled ) -> void {
        mOcclusionEnabled = enabled;
    }

    auto SkyLightComponent::IsOcclusionEnabled() const -> bool {
        return mOcclusionEnabled;
    }

    auto SkyLightComponent::SetOcclusionDistance( core::f32 distance ) -> void {
        mOcclusionDistance = glm::clamp( distance, .1f, 1000.0f );
    }

    auto SkyLightComponent::GetOcclusionDistance() const -> core::f32 {
        return mOcclusionDistance;
    }

    auto SkyLightComponent::SetOcclusionSamplesPerFrame( core::u32 samples ) -> void {
        mOcclusionSamplesPerFrame = glm::clamp( samples, 1u, 64u );
    }

    auto SkyLightComponent::GetOcclusionSamplesPerFrame() const -> core::u32 {
        return mOcclusionSamplesPerFrame;
    }

    auto SkyLightComponent::SetEnvironmentMaterial( material::MaterialHandle material ) -> void {
        if ( material && !dynamic_cast<material::SkyboxMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "A skylight requires a skybox material." );
        }

        mEnvironmentMaterial = eastl::move( material );
    }

    auto SkyLightComponent::GetEnvironmentMaterial() const -> material::MaterialHandle {
        return mEnvironmentMaterial;
    }

    auto SkyboxMaterialComponent::GetMaterial() const -> material::MaterialHandle {
        return mMaterial;
    }

    auto SkyboxMaterialComponent::SetMaterial( material::MaterialHandle material ) -> void {
        if ( !dynamic_cast<material::SkyboxMaterial *>( material.GetPtr() ) ) {
            return;
        }

        mMaterial = material;
    }

    VideoComponent::VideoComponent( const VideoComponent &other )
        : core::RevisionTracked{ other }, mPlaybackSettings{ other.mPlaybackSettings }, mClip{ other.mClip }, mMaterialAsset{ other.mMaterialAsset } {
    }

    auto VideoComponent::operator=( const VideoComponent &other ) -> VideoComponent & {
        if ( this != &other ) {
            ReleasePlayback();
            core::RevisionTracked::operator=( other );
            mPlaybackSettings = other.mPlaybackSettings;
            mClip = other.mClip;
            mMaterialAsset = other.mMaterialAsset;
            ++mMaterialRevision;
        }

        return *this;
    }

    auto VideoComponent::operator=( VideoComponent &&other ) noexcept -> VideoComponent & {
        if ( this != &other ) {
            ReleasePlayback();
            core::RevisionTracked::operator=( other );
            mPlaybackSettings = eastl::move( other.mPlaybackSettings );
            mClip = eastl::move( other.mClip );
            mMaterialAsset = eastl::move( other.mMaterialAsset );
            mPlayback = eastl::move( other.mPlayback );
            mPlayer = eastl::move( other.mPlayer );
            mFade = other.mFade;
            ++mMaterialRevision;
        }

        return *this;
    }

    VideoComponent::~VideoComponent() {
        ReleasePlayback();
    }

    auto VideoComponent::SetClip( const asset::AssetRef<asset::VideoClip> &clip ) -> void {
        if ( mClip.GetID() != clip.GetID() ) {
            ReleasePlayback();
            mClip = clip;
            BumpRevision();
        }
    }

    auto VideoComponent::SetPlaybackSettings( const mediaplayer::PlaybackSettings &settings ) -> void {
        mPlaybackSettings = settings;

        if ( mPlayback ) {
            mPlayback->SetSettings( settings );
        }

        BumpRevision();
    }

    auto VideoComponent::SetMaterialAsset( const filesystem::Path &path ) -> void {
        if ( mMaterialAsset != path ) {
            mMaterialAsset = path;
            mMaterialOverride.reset();
            ++mMaterialRevision;
            BumpRevision();
        }
    }

    auto VideoComponent::EditMaterial() -> material::VideoMaterialDescription & {
        if ( !mMaterialOverride ) {
            mMaterialOverride = GetMaterial();
        }

        // The caller changes it next; the renderer reads the material every frame.
        ++mMaterialRevision;
        return *mMaterialOverride;
    }

    auto VideoComponent::ClearMaterialOverride() -> void {
        if ( mMaterialOverride ) {
            mMaterialOverride.reset();
            ++mMaterialRevision;
        }
    }

    auto VideoComponent::UpdatePlayback( f64 timeStep, bool preview, bool active, float3 position ) -> void {
        if ( !active || !mClip.GetID() ) {
            ReleasePlayback();
            return;
        }

        auto *renderer{ renderer::RenderSystem::GetPtr() };

        if ( !renderer || !renderer->GetGpuDevice() ) {
            return;
        }

        if ( !mPlayback || mPlayback->IsPreview() != preview ) {
            ReleasePlayback();

            auto *audio{ audio::AudioService::GetPtr() };
            mPlayback = mediaplayer::VideoPlaybackHandle::New( mediaplayer::VideoPlaybackDescription{
                .mAsset = asset::AssetRegistryService::Get()->Load<asset::VideoClip>( mClip ),
                .mSettings = mPlaybackSettings,
                .mAudioDevice = audio ? audio->GetDevice() : nullptr,
                .mPreview = preview,
            } );
            mPlayer = mediaplayer::VideoPlayerHandle::New( *renderer->GetGpuDevice(), mPlayback, &renderer->GetVideoBitstreams() );
        }

        mPlayback->SetPosition( position );
        mPlayback->Update( timeStep );

        // The picture fades in once a frame is shown and out when the video stops.
        const auto state{ mPlayback->GetState() };
        const bool showing{ mPlayer->GetCurrentFrame() && ( state == mediaplayer::PlaybackState::ePlaying || state == mediaplayer::PlaybackState::ePaused ||
                                                            GetMaterial().mOffState != material::VideoOffState::eOffColor ) };
        const auto fadeSeconds{ GetMaterial().mFadeSeconds };
        const auto step{ fadeSeconds > 0.0f ? static_cast<f32>( timeStep ) / fadeSeconds : 1.0f };
        mFade = glm::clamp( mFade + ( showing ? step : -step ), 0.0f, 1.0f );
    }

    auto VideoComponent::ReleasePlayback() -> void {
        mPlayer.Reset();
        mPlayback.Reset();
        mFade = 0.0f;
    }

    auto VideoComponent::GetClip() const -> const asset::AssetRef<asset::VideoClip> & {
        return mClip;
    }

    auto VideoComponent::GetPlaybackSettings() const -> const mediaplayer::PlaybackSettings & {
        return mPlaybackSettings;
    }

    auto VideoComponent::GetMaterialAsset() const -> const filesystem::Path & {
        return mMaterialAsset;
    }

    auto VideoComponent::RefreshMaterial() const -> void {
        if ( mMaterialAsset != mLoadedMaterial ) {
            mLoadedMaterial = mMaterialAsset;
            mMaterialRequest = {};
            mMaterialData = {};
            ++mMaterialRevision;

            if ( !mMaterialAsset.IsEmpty() ) {
                mMaterialRequest = asset::AssetRegistryService::Get()->LoadNow<asset::Material>( mMaterialAsset );
                const auto resource{ mMaterialRequest.GetResource() };

                if ( dynamic_cast<const material::VideoMaterial *>( resource.GetPtr() ) ) {
                    mMaterialData = resource.As<material::VideoMaterial>();
                }
                else {
                    MKT_CORE_LOGGER_WARN( "'{}' is not a video material; the screen uses the default.", mMaterialAsset.GetC_Str() );
                }
            }
        }

        // Screens share the loaded material, so edits and graph changes show on all of them.
        if ( mMaterialData && mMaterialData->GetSettingsRevision() != mLoadedSettingsRevision ) {
            mLoadedSettingsRevision = mMaterialData->GetSettingsRevision();
            ++mMaterialRevision;
        }
    }

    auto VideoComponent::GetMaterialResource() const -> material::VideoMaterialHandle {
        RefreshMaterial();
        return mMaterialData;
    }

    auto VideoComponent::GetMaterial() const -> const material::VideoMaterialDescription & {
        static const material::VideoMaterialDescription kDefault{};

        if ( mMaterialOverride ) {
            return *mMaterialOverride;
        }

        RefreshMaterial();
        return mMaterialData ? mMaterialData->GetSettings() : kDefault;
    }

    auto VideoComponent::GetMaterialRevision() const -> u64 {
        RefreshMaterial();
        return mMaterialRevision;
    }

    auto VideoComponent::GetPlayback() const -> mediaplayer::VideoPlaybackHandle {
        return mPlayback;
    }

    auto VideoComponent::GetPlayer() const -> mediaplayer::VideoPlayerHandle {
        return mPlayer;
    }

    auto VideoComponent::GetFade() const -> f32 {
        return mFade;
    }
}// namespace mikoto::scene
