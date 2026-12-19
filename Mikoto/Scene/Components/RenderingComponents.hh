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

#ifndef MIKOTO_SCENE_COMPONENTS_RENDERING_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_RENDERING_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Material/Material.hh>
#include <Material/TextMaterial.hh>
#include <Material/VideoMaterial.hh>

#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Text/Font.hh>
#include <MediaPlayer/Video/VideoPlayer.hh>

#include <Scene/Components/DecalComponent.hh>
#include <Scene/GeometryChanges.hh>
#include <Scene/SceneCamera.hh>

#include <Text/Utility.hh>

namespace mikoto::renderer {
    class ISceneRenderer;
}

namespace mikoto::scene {
    class World;
    class CameraComponent;

    class MaterialComponent : public GeometryChangeSource {
    public:
        // Is internal is used for material that are part of loaded models
        explicit MaterialComponent( material::MaterialHandle mat =
                                        material::MaterialHandle::CreateEmpty(),
            bool isInternal = true );

        auto SetIsInternal( bool value ) -> void;
        auto SetMaterial( material::MaterialHandle mat ) -> void;

        MKT_NODISCARD auto HasMaterial() const -> bool;
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;

        // Borrow for render gathering without incrementing the reference count.
        MKT_NODISCARD auto GetMaterialReference() const -> const material::MaterialHandle &;
        MKT_NODISCARD auto IsInternal() const -> bool;

        ~MaterialComponent() = default;

        MKT_PUSH_DEFAULT_MOVE_AND_COPY( MaterialComponent );

    private:
        bool mIsInternalMaterial{ true };
        material::MaterialHandle mMaterial{};
        // Authoring graph ownership belongs to the concrete material asset.
    };

    /**
     * This component will contain the data to render an object, such
     * as vertex buffers, index buffers, although this component won't be visible
     * in the editor UI
     * */
    class MeshComponent : public GeometryChangeSource {
    public:
        explicit MeshComponent( asset::ModelHandle model = asset::ModelHandle::CreateEmpty(), core::i32 meshIndex = {} );
        MKT_PUSH_DEFAULT_MOVE_AND_COPY( MeshComponent );
        /** Release only render residency; mesh identity, transforms and scene edits survive. */
        auto UpdateResidency( bool wanted ) -> void;
        MKT_NODISCARD auto GetStreamingCenter() const -> const core::float3 &;
        MKT_NODISCARD auto GetStreamingExtent() const -> const core::float3 &;

        ~MeshComponent() = default;

        auto SetMesh( asset::ModelHandle model, core::i32 meshIndex ) -> void;

        auto SetAnimator( core::u64 id ) -> void;

        MKT_NODISCARD auto GetMeshIndex() const -> core::i32;
        MKT_NODISCARD auto GetModelPath() const -> const filesystem::Path &;

        MKT_NODISCARD auto HasMesh() const -> bool;
        MKT_NODISCARD auto GetMesh() const -> const asset::MeshNode *;

        MKT_NODISCARD auto GetMesh() -> asset::MeshNode *;

        MKT_NODISCARD auto GetModel() -> asset::ModelHandle;
        MKT_NODISCARD auto GetModel() const -> asset::ModelHandle;

        MKT_NODISCARD auto GetName() const -> eastl::string_view;

        MKT_NODISCARD auto IsSkinned() const -> bool;
        MKT_NODISCARD auto HasArmature() const -> bool;

        MKT_NODISCARD auto HasAnimations() const -> bool;

        /** The decal layers left to the renderer: the default layer for still meshes, none for
         * skinned ones ( decals swim on deforming surfaces ). */
        static constexpr core::u32 kDecalLayersAutomatic{ 0xFFFFFFFFu };

        /** The decal layers this mesh receives ( scene::kDecalLayer* bits ), or kDecalLayersAutomatic. */
        auto SetDecalLayers( core::u32 layers ) -> void;
        MKT_NODISCARD auto GetDecalLayers() const -> core::u32;

        /** How a mesh decal ( trims, edge wear, road lines ) lies over the surface beneath it. Either way
         * it sits slightly in front in depth, casts no shadow and receives no projected decals. */
        enum class DecalMeshMode : core::u32 {
            eNone,
            eBlended,// its whole lit surface, drawn with the transparent ones, whatever its material's alpha mode
            eBuffer, // through the DBuffer: only mDecalMeshChannels of its material change the surface ( raster only )
        };

        auto SetDecalMeshMode( DecalMeshMode mode ) -> void;
        MKT_NODISCARD auto GetDecalMeshMode() const -> DecalMeshMode;
        MKT_NODISCARD auto IsDecalMesh() const -> bool;

        /** The decal channels a DBuffer mesh decal writes ( scene::kDecalChannel* bits ). */
        auto SetDecalMeshChannels( core::u32 channels ) -> void;
        MKT_NODISCARD auto GetDecalMeshChannels() const -> core::u32;

    private:
        core::i32 mMeshIndex{ -1 };
        core::u32 mDecalLayers{ kDecalLayersAutomatic };
        DecalMeshMode mDecalMeshMode{ DecalMeshMode::eNone };
        core::u32 mDecalMeshChannels{ kDecalChannelAll };

        asset::ModelHandle mModel{};
        asset::AssetHandle<asset::Model> mResidencyRequest{};
        core::float3 mStreamingCenter{};
        core::float3 mStreamingExtent{};
        std::chrono::steady_clock::time_point mLastResidentUse{ std::chrono::steady_clock::now() };
        bool mStreamingPinned{};

        filesystem::Path mPath{};
        std::string mName{};

        // Animator Controlling this mesh
        // We need to make sure the passed animation
        // uses an skeleton that is compatible with the bone IDs of this mesh
        core::u64 mAnimatorID{};
        bool mIsSkinned{ false };
    };

    class LightComponent {
    public:
        explicit LightComponent( renderer::LightType type = renderer::LightType::ePoint );

        LightComponent( const LightComponent &other ) = default;
        LightComponent( LightComponent &&other ) = default;

        auto operator=( const LightComponent &other ) -> LightComponent & = default;
        auto operator=( LightComponent &&other ) -> LightComponent & = default;

        ~LightComponent() = default;
        auto SetActiveType( const renderer::LightType type ) -> void;

        MKT_NODISCARD auto IsTypeActive( const renderer::LightType type ) const -> bool;

        MKT_NODISCARD auto GetActiveType() const -> renderer::LightType;

        template<typename T>
        MKT_NODISCARD auto Get() -> T & {
            MKT_BEGIN_PROFILER();
            if constexpr ( std::is_same_v<T, renderer::PointLight> ) {
                return mPointLight;
            }
            else if constexpr ( std::is_same_v<T, renderer::SpotLight> ) {
                return mSpotLight;
            }
            else if constexpr ( std::is_same_v<T, renderer::DirectionalLight> ) {
                return mDirectionalLight;
            }
            else if constexpr ( std::is_same_v<T, renderer::AreaLight> ) {
                return mAreaLight;
            }
            else {
                MKT_STATIC_ASSERT( false, "Unsupported light type in LightComponent::Get()" );
            }
        }

        template<typename T>
        MKT_NODISCARD auto Get() const -> const T & {
            MKT_BEGIN_PROFILER();
            if constexpr ( std::is_same_v<T, renderer::PointLight> ) {
                return mPointLight;
            }
            else if constexpr ( std::is_same_v<T, renderer::SpotLight> ) {
                return mSpotLight;
            }
            else if constexpr ( std::is_same_v<T, renderer::DirectionalLight> ) {
                return mDirectionalLight;
            }
            else if constexpr ( std::is_same_v<T, renderer::AreaLight> ) {
                return mAreaLight;
            }
            else {
                MKT_STATIC_ASSERT( false, "Unsupported light type in LightComponent::Get()" );
            }
        }

    private:
        renderer::SpotLight mSpotLight{};
        renderer::PointLight mPointLight{};
        renderer::AreaLight mAreaLight{};
        renderer::DirectionalLight mDirectionalLight{};

        renderer::LightType mType{ renderer::LightType::ePoint };
    };

    /**
     * Plays a video on the actor's mesh. Copies carry authoring settings; each scene instance owns
     * its own playback and player. The surface material stays the screen's own ( glass, bezel );
     * the video material says how the picture shows on it.
     */
    class VideoComponent : public core::RevisionTracked {
    public:
        VideoComponent() = default;
        VideoComponent( const VideoComponent &other );
        VideoComponent( VideoComponent && ) noexcept = default;
        auto operator=( const VideoComponent &other ) -> VideoComponent &;
        auto operator=( VideoComponent &&other ) noexcept -> VideoComponent &;
        ~VideoComponent();

        auto SetClip( const asset::AssetRef<asset::VideoClip> &clip ) -> void;
        auto SetPlaybackSettings( const mediaplayer::PlaybackSettings &settings ) -> void;
        /** A video material file ( .mktmtl, Type VideoMaterial ); empty uses the built-in default. */
        auto SetMaterialAsset( const filesystem::Path &path ) -> void;
        /** This screen's own copy of the video material, made on first use ( scripts change it at runtime ).
         * @details Not saved; setting the asset again or ClearMaterialOverride returns to the asset. */
        MKT_NODISCARD auto EditMaterial() -> material::VideoMaterialDescription &;
        auto ClearMaterialOverride() -> void;
        auto UpdatePlayback( core::f64 timeStep, bool preview, bool active, core::float3 position ) -> void;
        auto ReleasePlayback() -> void;

        MKT_NODISCARD auto GetClip() const -> const asset::AssetRef<asset::VideoClip> &;
        MKT_NODISCARD auto GetPlaybackSettings() const -> const mediaplayer::PlaybackSettings &;
        MKT_NODISCARD auto GetMaterialAsset() const -> const filesystem::Path &;
        /** The video material in use: this screen's override, else the material file's settings ( with its
         * graph applied ) when it loads, else the default. */
        MKT_NODISCARD auto GetMaterial() const -> const material::VideoMaterialDescription &;
        /** The loaded video material, shared by every screen using the file; editing it changes them all. */
        MKT_NODISCARD auto GetMaterialResource() const -> material::VideoMaterialHandle;
        /** Changes whenever the video material in use changes. */
        MKT_NODISCARD auto GetMaterialRevision() const -> core::u64;
        MKT_NODISCARD auto GetPlayback() const -> mediaplayer::VideoPlaybackHandle;
        MKT_NODISCARD auto GetPlayer() const -> mediaplayer::VideoPlayerHandle;
        /** 0 shows the off state, 1 the picture; eases over the material's fade time. */
        MKT_NODISCARD auto GetFade() const -> core::f32;

    private:
        auto RefreshMaterial() const -> void;

        mediaplayer::PlaybackSettings mPlaybackSettings{};
        asset::AssetRef<asset::VideoClip> mClip{};
        filesystem::Path mMaterialAsset{};
        mediaplayer::VideoPlaybackHandle mPlayback{};
        mediaplayer::VideoPlayerHandle mPlayer{};
        core::f32 mFade{};
        eastl::optional<material::VideoMaterialDescription> mMaterialOverride{};

        // The material file in use, loaded through the registry and shared like any material.
        mutable asset::AssetHandle<asset::Material> mMaterialRequest{};
        mutable material::VideoMaterialHandle mMaterialData{};
        mutable filesystem::Path mLoadedMaterial{};
        mutable core::u64 mLoadedSettingsRevision{};
        mutable core::u64 mMaterialRevision{ 1 };
    };

    enum class TextureRenderOutput {
        eBaseColor,
        eEmissive
    };

    enum class TextureRenderRate {
        e30FPS,
        e60FPS,
        e120FPS
    };

    enum class TextureRenderPath {
        eRasterization,
        ePathTracing,
    };

    class TextureRenderComponent final {
    public:
        TextureRenderComponent();

        TextureRenderComponent( const TextureRenderComponent &other );
        TextureRenderComponent( TextureRenderComponent &&other ) noexcept;

        auto operator=( TextureRenderComponent &&other ) noexcept -> TextureRenderComponent &;
        auto operator=( const TextureRenderComponent &other ) -> TextureRenderComponent &;

        ~TextureRenderComponent();

        auto SetRenderRate( TextureRenderRate rate ) -> void;
        auto SetRenderPath( TextureRenderPath path ) -> void;
        auto SetRenderOutput( TextureRenderOutput output ) -> void;

        auto SetCamera( const scene::Camera *camera, core::u64 entityID = 0 ) -> void;
        auto SetResolution( renderer::rhi::RenderResolution resolution ) -> void;

        /** Prepares the stable rendering material before any capture extracts the world.
         *
         * @param source Authored material to clone; the asset itself remains unchanged.
         */
        auto PrepareMaterial( const material::MaterialHandle &source ) -> void;

        auto Update( World &scene, const CameraComponent &camera, const core::float4x4 &cameraWorld,
            const material::MaterialHandle &source, core::f32 timeStep ) -> void;

        MKT_NODISCARD auto GetRenderer() -> renderer::ISceneRenderer *;
        MKT_NODISCARD auto GetRenderRate() const -> TextureRenderRate;
        MKT_NODISCARD auto GetRenderPath() const -> TextureRenderPath;
        MKT_NODISCARD auto GetCamera() const -> const scene::Camera *;
        MKT_NODISCARD auto GetCameraEntityID() const -> core::u64;
        MKT_NODISCARD auto GetRenderOutput() const -> TextureRenderOutput;
        /** Retrieves the canonical capture material, independent of the current view.
         *
         * @return Rendering-only material, or empty when no capture material is available.
         */
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;
        /** Retrieves the material visible in the currently rendered view.
         *
         * @return Capture material, or empty during self-capture to use the authored fallback.
         */
        MKT_NODISCARD auto GetViewMaterial() const -> material::MaterialHandle;
        MKT_NODISCARD auto GetTexture() const -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto GetTextureRevision() const -> core::u64;
        MKT_NODISCARD auto GetResolution() const -> renderer::rhi::RenderResolution;

    private:
        struct Runtime;

        const scene::Camera *mCamera{};
        core::u64 mCameraEntityID{};
        eastl::unique_ptr<Runtime> mRuntime{};
        renderer::rhi::RenderResolution mResolution{ renderer::rhi::RenderResolution::e1080P };

        TextureRenderRate mRenderRate{ TextureRenderRate::e30FPS };
        TextureRenderPath mRenderPath{ TextureRenderPath::eRasterization };
        TextureRenderOutput mRenderOutput{ TextureRenderOutput::eBaseColor };
        bool mCaptureDirty{ true };
    };

    class CameraComponent {
    public:
        explicit CameraComponent( platform::IWindow *window = nullptr );

        CameraComponent( const CameraComponent &other ) = default;
        CameraComponent( CameraComponent &&other ) = default;

        auto operator=( const CameraComponent &other ) -> CameraComponent & = default;
        auto operator=( CameraComponent &&other ) -> CameraComponent & = default;

        auto SetGamma( float gamma ) -> void;
        auto SetMainCamera( bool main ) -> void;
        auto SetSkyboxBlur( float value ) -> void;
        auto SetExposure( float exposure ) -> void;
        auto SetFixedAspectRatio( bool value ) -> void;

        auto SetClearFlags( CameraClearFlags bg ) -> void;
        auto SetClearColor( const renderer::rhi::Color &color ) -> void;

        auto OnViewportResize( core::f32 width, core::f32 height ) -> void;

        MKT_NODISCARD auto HasCamera() const -> bool;
        MKT_NODISCARD auto IsMainCamera() const -> bool;

        MKT_NODISCARD auto GetCamera() -> SceneCamera &;
        MKT_NODISCARD auto GetCamera() const -> const SceneCamera &;

        MKT_NODISCARD auto IsAspectRatioFixed() const -> bool;

        MKT_NODISCARD auto GetClearFlags() const -> CameraClearFlags;

        MKT_NODISCARD auto GetClearColor() const -> renderer::rhi::Color;

        MKT_NODISCARD auto GetGamma() const -> float;
        MKT_NODISCARD auto GetExposure() const -> float;
        MKT_NODISCARD auto GetSkyboxBlur() const -> float;

        ~CameraComponent() = default;

    private:
        // Gamma, exposure, background and clear colour live in the camera's CameraLook.
        core::Ref<scene::SceneCamera> mCamera{};

        bool mMainCam{ true };
        bool mFixedAspectRatio{ false };
    };

    enum class TextBackend { eMSDF,
        eSlug };
    enum class TextAlignment { eLeft,
        eCenter,
        eRight };

    class TextComponent {
    public:
        explicit TextComponent() = default;

        TextComponent( eastl::string_view textContent, float size, float spacing, bool isWorld );

        TextComponent( const TextComponent &other ) = default;
        TextComponent( TextComponent &&other ) = default;

        auto operator=( const TextComponent &other ) -> TextComponent & = default;
        auto operator=( TextComponent &&other ) -> TextComponent & = default;

        auto SetFont( renderer::FontHandle font ) -> void;

        auto SetCamera( const Camera *camera ) -> void;

        auto SetIsWorldText( bool value ) -> void;

        auto SetOutlineWidth( core::f32 width ) -> void;
        auto SetOutlineColor( const core::float4 &color ) -> void;

        /** A rounded card behind screen text; zero alpha draws none. */
        auto SetBackground( const core::float4 &color ) -> void;
        auto SetBackgroundPadding( core::f32 pixels ) -> void;
        auto SetMaterial( core::Ref<material::TextMaterial> material ) -> void;

        auto SetBackend( TextBackend value ) -> void;
        auto SetAlignment( TextAlignment value ) -> void;
        auto SetLineSpacing( float value ) -> void;

        auto SetSize( float value ) -> void;
        auto SetSize( const float value, bool world ) -> void;
        auto SetSpacing( float value ) -> void;
        auto SetSpacing( const float value, bool world ) -> void;

        auto SetContents( const eastl::string_view content ) -> void;

        template<typename... Args>
        auto SetColor( Args &&...args ) -> void {
            MKT_BEGIN_PROFILER();
            mColor = core::float4{ eastl::forward<Args>( args )... };
        }

        MKT_NODISCARD auto HasFont() const -> bool;
        MKT_NODISCARD auto IsWorldText() const -> bool;
        MKT_NODISCARD auto GetCamera() const -> const Camera *;

        MKT_NODISCARD auto GetFont() const -> const renderer::Font *;
        MKT_NODISCARD auto GetFontHandle() const -> renderer::FontHandle;
        MKT_NODISCARD auto GetColor() const -> const core::float4 &;

        MKT_NODISCARD auto GetMaterial() const -> core::Ref<material::TextMaterial>;

        MKT_NODISCARD auto GetRenderColor() const -> core::float4;

        MKT_NODISCARD auto GetSize() const -> float;
        MKT_NODISCARD auto GetSpacing() const -> float;
        MKT_NODISCARD auto GetSize( bool world ) const -> float;
        MKT_NODISCARD auto GetSpacing( bool world ) const -> float;
        MKT_NODISCARD auto GetScreenPlacement() -> text::ScreenPlacement &;
        MKT_NODISCARD auto GetScreenPlacement() const -> const text::ScreenPlacement &;
        MKT_NODISCARD auto GetLineSpacing() const -> float;
        MKT_NODISCARD auto GetAlignment() const -> TextAlignment;
        MKT_NODISCARD auto GetBackend() const -> TextBackend;
        MKT_NODISCARD auto GetOutlineWidth() const -> core::f32;
        MKT_NODISCARD auto GetOutlineColor() const -> const core::float4 &;
        MKT_NODISCARD auto GetBackground() const -> const core::float4 &;
        MKT_NODISCARD auto GetBackgroundPadding() const -> core::f32;

        static constexpr core::f32 kMaxBackgroundPadding{ 64.0f };

        MKT_NODISCARD auto GetContents() const -> const eastl::string &;
        MKT_NODISCARD auto GetUnicodeContents() const -> const text::UnicodeString &;

        MKT_NODISCARD static auto GetMinLetterSpacing() -> float;
        MKT_NODISCARD static auto GetMaxLetterSpacing() -> float;

        MKT_NODISCARD static auto GetMinLetterSize() -> float;
        MKT_NODISCARD static auto GetMaxLetterSize() -> float;

    private:
        renderer::FontHandle mFont{};
        const Camera *mCamera{ nullptr };

        // Preserve UTF-8 for editing/serialization
        // and decode only on edits.
        eastl::string mTextContent{};
        text::UnicodeString mStringContent{};

        core::float4 mColor{ 1.0f, 1.0f, 0.4f, 1.0f };
        core::Ref<material::TextMaterial> mMaterial{};

        core::f32 mWorldSize{ 1.0f };

        core::f32 mWorldSpacing{};
        core::f32 mScreenSpacing{};
        core::f32 mLineSpacing{ 1.0f };
        core::f32 mScreenSize{ 32.0f };

        core::f32 mOutlineWidth{};
        core::float4 mOutlineColor{ 0, 0, 0, 1 };
        core::float4 mBackground{ 0, 0, 0, 0 };
        core::f32 mBackgroundPadding{ 10.0f };

        text::ScreenPlacement mScreenPlacement{};

        TextBackend mBackend{ TextBackend::eSlug };
        TextAlignment mAlignment{ TextAlignment::eLeft };

        bool mIsWorldText{ false };
    };

    /** Spatial post-processing policy. Material assets stay reusable; placement,
     *  priority and exposure overrides belong to the scene instance.
     */
    class PostProcessVolumeComponent {
    public:
        explicit PostProcessVolumeComponent( material::MaterialHandle material = {} );
        auto SetSettings( const PostProcessVolumeSettings &settings ) -> void;
        auto SetMaterial( material::MaterialHandle material ) -> void;
        auto SetSceneMaterialEntityID( core::u64 entityID ) -> void;
        MKT_NODISCARD auto GetSettings() const -> const PostProcessVolumeSettings &;
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;
        MKT_NODISCARD auto GetSceneMaterialEntityID() const -> core::u64;

    private:
        PostProcessVolumeSettings mSettings{};
        material::MaterialHandle mMaterial{};
        core::u64 mSceneMaterialEntityID{};
    };

    class PostProcessMaterialComponent {
    public:
        explicit PostProcessMaterialComponent( material::MaterialHandle material = {} );

        PostProcessMaterialComponent( const PostProcessMaterialComponent &other ) = default;
        PostProcessMaterialComponent( PostProcessMaterialComponent &&other ) = default;

        auto operator=( const PostProcessMaterialComponent &other ) -> PostProcessMaterialComponent & = default;
        auto operator=( PostProcessMaterialComponent &&other ) -> PostProcessMaterialComponent & = default;

        auto SetCameraEntityID( core::u64 id ) -> void;
        auto SetMaterial( material::MaterialHandle material ) -> void;

        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;
        MKT_NODISCARD auto GetCameraEntityID() const -> core::u64;

        ~PostProcessMaterialComponent() = default;

    private:
        core::u64 mCameraEntityID{};
        material::MaterialHandle mMaterial{};
    };

    enum class SkyLightSource : core::u32 {
        eAtmosphere,
        eEnvironmentMap
    };

    /** Global sky illumination. The lowest active entity GUID selects one skylight. */
    class SkyLightComponent final {
    public:
        auto SetEnabled( bool enabled ) -> void;
        auto SetSource( SkyLightSource source ) -> void;
        auto SetIntensity( core::f32 intensity ) -> void;
        auto SetOcclusionEnabled( bool enabled ) -> void;
        auto SetOcclusionDistance( core::f32 distance ) -> void;
        auto SetOcclusionSamplesPerFrame( core::u32 samples ) -> void;
        auto SetEnvironmentMaterial( material::MaterialHandle material ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetSource() const -> SkyLightSource;
        MKT_NODISCARD auto GetIntensity() const -> core::f32;
        MKT_NODISCARD auto IsOcclusionEnabled() const -> bool;
        MKT_NODISCARD auto GetOcclusionDistance() const -> core::f32;
        MKT_NODISCARD auto GetOcclusionSamplesPerFrame() const -> core::u32;
        MKT_NODISCARD auto GetEnvironmentMaterial() const -> material::MaterialHandle;

    private:
        bool mEnabled{ true };
        SkyLightSource mSource{ SkyLightSource::eAtmosphere };
        core::f32 mIntensity{ 1.0f };
        bool mOcclusionEnabled{ true };
        core::f32 mOcclusionDistance{ 50.0f };
        core::u32 mOcclusionSamplesPerFrame{ 2 };
        material::MaterialHandle mEnvironmentMaterial{};
    };

    class SkyboxMaterialComponent {
    public:
        explicit SkyboxMaterialComponent() = default;

        SkyboxMaterialComponent( const SkyboxMaterialComponent &other ) = default;
        SkyboxMaterialComponent( SkyboxMaterialComponent &&other ) = default;

        auto operator=( const SkyboxMaterialComponent &other ) -> SkyboxMaterialComponent & = default;
        auto operator=( SkyboxMaterialComponent &&other ) -> SkyboxMaterialComponent & = default;

        auto SetMaterial( material::MaterialHandle material ) -> void;

        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;

        ~SkyboxMaterialComponent() = default;

    private:
        material::MaterialHandle mMaterial{};
    };

    class ParticleSimulatorComponent {
    public:
        explicit ParticleSimulatorComponent();

        ParticleSimulatorComponent( const ParticleSimulatorComponent &other ) = default;
        ParticleSimulatorComponent( ParticleSimulatorComponent &&other ) noexcept = default;

        auto operator=( const ParticleSimulatorComponent &other ) -> ParticleSimulatorComponent & = default;
        auto operator=( ParticleSimulatorComponent &&other ) noexcept -> ParticleSimulatorComponent & = default;

        auto SetEffect( asset::ParticleEffectHandle effect ) -> void;
        auto SetEmitter( core::usize index, renderer::ParticleEmitterHandle emitter ) -> void;
        /** Switching simulation restarts this component's emitter instances only. */
        auto SetSimulationMode( renderer::ParticleSimulationMode mode ) -> void;
        auto Update( core::f32 timeStep, const core::float4x4 &world, core::u64 seed ) -> void;

        MKT_NODISCARD auto GetSimulationMode() const -> renderer::ParticleSimulationMode;

        MKT_NODISCARD auto GetEffect() const -> const asset::ParticleEffectHandle &;
        MKT_NODISCARD auto GetInstances() -> eastl::span<renderer::ParticleEmitterInstance>;
        MKT_NODISCARD auto GetInstances() const -> eastl::span<const renderer::ParticleEmitterInstance>;

    private:
        // GPU by default; the CPU target stays as the fallback.
        renderer::ParticleSimulationMode mSimulationMode{ renderer::ParticleSimulationMode::eGpu };
        asset::ParticleEffectHandle mEffect{};
        eastl::vector<renderer::ParticleEmitterInstance> mInstances{};
    };

    class CanvasComponent {
    public:
        explicit CanvasComponent( const scene::Camera *camera = nullptr );

        CanvasComponent( const CanvasComponent &other ) = default;
        CanvasComponent( CanvasComponent &&other ) = default;

        auto operator=( const CanvasComponent &other ) -> CanvasComponent & = default;
        auto operator=( CanvasComponent &&other ) -> CanvasComponent & = default;

        ~CanvasComponent() = default;

        MKT_NODISCARD auto GetCanvas() -> renderer::Canvas &;
        MKT_NODISCARD auto GetCanvas() const -> const renderer::Canvas &;

    private:
        renderer::Canvas mCanvas{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_RENDERING_COMPONENTS_HH
