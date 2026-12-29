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

    using namespace mikoto::core;
    using namespace mikoto::renderer;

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

    auto TextureRenderComponent::SetCameraEntityID( core::u64 entityID ) -> void {
        if ( mCameraEntityID != entityID ) {
            mCameraEntityID = entityID;
            BumpRevision();
        }
    }

    auto TextureRenderComponent::SetFrameRate( core::u32 rate ) -> void {
        rate = glm::clamp( rate, 1u, kMaxFrameRate );

        if ( mFrameRate != rate ) {
            mFrameRate = rate;
            BumpRevision();
        }
    }

    auto TextureRenderComponent::SetRenderPath( TextureRenderPath path ) -> void {
        if ( mRenderPath != path ) {
            mRenderPath = path;
            BumpRevision();
        }
    }

    auto TextureRenderComponent::SetMaterialAsset( const filesystem::Path &path ) -> void {
        if ( mMaterialAsset != path ) {
            mMaterialAsset = path;
            BumpRevision();
        }
    }

    auto TextureRenderComponent::SetResolution( renderer::rhi::RenderResolution resolution ) -> void {
        if ( mResolution != resolution ) {
            mResolution = resolution;
            BumpRevision();
        }
    }

    auto TextureRenderComponent::GetCameraEntityID() const -> core::u64 {
        return mCameraEntityID;
    }

    auto TextureRenderComponent::GetFrameRate() const -> core::u32 {
        return mFrameRate;
    }

    auto TextureRenderComponent::GetRenderPath() const -> TextureRenderPath {
        return mRenderPath;
    }

    auto TextureRenderComponent::GetMaterialAsset() const -> const filesystem::Path & {
        return mMaterialAsset;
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

    auto CameraComponent::SetPriority( const core::i32 priority ) -> void {
        mPriority = priority;
    }

    auto CameraComponent::SetBlendTime( const core::f32 seconds ) -> void {
        mBlendTime = glm::max( seconds, 0.0f );
    }

    auto CameraComponent::GetPriority() const -> core::i32 {
        return mPriority;
    }

    auto CameraComponent::GetBlendTime() const -> core::f32 {
        return mBlendTime;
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
        mCamera->SetExposureSettings( {} );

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

    auto CameraComponent::SetSkyboxBlur( float value ) -> void {
        MKT_BEGIN_PROFILER();
        EditCameraLook( mCamera, [value]( CameraLook &look ) { look.mSkyboxBlur = math::Clamp( value, 0.0f, 1.0f ); } );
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
        const auto* mesh{ GetMesh() };
        return mesh && !mesh->GetSkinBinding().mJoints.empty();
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

    auto MeshComponent::SetShadowOnly( bool value ) -> void {
        if ( mIsShadowOnly != value ) {
            mIsShadowOnly = value;
            NotifyGeometryChanged();
        }
    }

    auto MeshComponent::IsShadowOnly() const -> bool {
        return mIsShadowOnly;
    }

    auto MeshComponent::SetReplaced( bool value ) -> void {
        if ( mIsReplaced != value ) {
            mIsReplaced = value;
            NotifyGeometryChanged();
        }
    }

    auto MeshComponent::IsReplaced() const -> bool {
        return mIsReplaced;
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

    auto LightComponent::GetActiveLight() -> renderer::LightObject * {
        switch ( mType ) {
            case renderer::LightType::eDirectional:
                return &mDirectionalLight;
            case renderer::LightType::ePoint:
                return &mPointLight;
            case renderer::LightType::eSpot:
                return &mSpotLight;
            case renderer::LightType::eAreaLight:
                return &mAreaLight;
            default:
                return nullptr;
        }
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
        return mStyle.mColor;
    }

    auto TextComponent::SetStyle( const text::TextStyle &style ) -> void {
        const core::float2 offsetLimit{ text::kMaxShadowOffset };
        mStyle = style;
        mStyle.mOutlineWidth = glm::clamp( style.mOutlineWidth, 0.0f, text::kMaxOutlineWidth );
        mStyle.mShadowOffset = glm::clamp( style.mShadowOffset, -offsetLimit, offsetLimit );
        mStyle.mShadowBlur = glm::clamp( style.mShadowBlur, 0.0f, text::kMaxShadowBlur );
        mStyle.mGlowRadius = glm::clamp( style.mGlowRadius, 0.0f, text::kMaxGlowRadius );
    }

    auto TextComponent::SetCastShadows( bool value ) -> void {
        mCastsShadows = value;
    }

    auto TextComponent::SetDepth( core::f32 depth ) -> void {
        mDepth = glm::max( depth, 0.0f );
    }

    auto TextComponent::SetBevel( core::f32 bevel ) -> void {
        mBevel = glm::max( bevel, 0.0f );
    }

    auto TextComponent::SetFrontMaterial( material::MaterialHandle material ) -> void {
        mFrontMaterial = eastl::move( material );
    }

    auto TextComponent::SetSideMaterial( material::MaterialHandle material ) -> void {
        mSideMaterial = eastl::move( material );
    }

    auto TextComponent::GetStyle() const -> const text::TextStyle & {
        return mStyle;
    }

    auto TextComponent::GetRenderStyle() const -> text::TextStyle {
        auto style{ mStyle };
        style.mColor = GetRenderColor();
        return style;
    }

    auto TextComponent::GetRenderColor() const -> core::float4 {
        return mMaterial ? mMaterial->Evaluate( mStyle.mColor ) : mStyle.mColor;
    }

    auto TextComponent::GetLayoutOptions() const -> text::LayoutOptions {
        return {
            .mSize = GetSize(),
            .mLetterSpacing = GetSpacing(),
            .mLineSpacing = GetLineSpacing(),
            .mAlignment = static_cast<text::Alignment>( mAlignment ),
            .mYDown = !mIsWorldText,
        };
    }

    auto TextComponent::GetDepth() const -> core::f32 {
        return mDepth;
    }

    auto TextComponent::GetBevel() const -> core::f32 {
        return mBevel;
    }

    auto TextComponent::IsCastingShadows() const -> bool {
        return mCastsShadows;
    }

    auto TextComponent::GetFrontMaterial() const -> const material::MaterialHandle & {
        return mFrontMaterial;
    }

    auto TextComponent::GetSideMaterial() const -> const material::MaterialHandle & {
        return mSideMaterial;
    }

    auto TextComponent::IsExtruded() const -> bool {
        return mIsWorldText && mDepth > 0.0f;
    }

    auto TextComponent::SetMaterial( core::Ref<material::TextMaterial> material ) -> void {
        mMaterial = eastl::move( material );
    }

    auto TextComponent::GetMaterial() const -> core::Ref<material::TextMaterial> {
        return mMaterial;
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
        mSource = source < SkyLightSource::eCount ? source : SkyLightSource::eAtmosphere;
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

    auto SkyLightComponent::SetPicture( material::MaterialHandle material ) -> void {
        if ( material && !dynamic_cast<material::SkyboxMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "A sky's picture is a skybox material." );
        }

        mPicture = eastl::move( material );
    }

    auto SkyLightComponent::GetPicture() const -> material::MaterialHandle {
        return mPicture;
    }

    auto VideoComponent::SetClip( const asset::AssetRef<asset::VideoClip> &clip ) -> void {
        if ( mClip.GetID() != clip.GetID() ) {
            mClip = clip;
            BumpRevision();
        }
    }

    auto VideoComponent::SetPlaybackSettings( const mediaplayer::PlaybackSettings &settings ) -> void {
        mPlaybackSettings = settings;
        BumpRevision();
    }

    auto VideoComponent::SetMaterialAsset( const filesystem::Path &path ) -> void {
        if ( mMaterialAsset != path ) {
            mMaterialAsset = path;
            BumpRevision();
        }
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
}// namespace mikoto::scene
