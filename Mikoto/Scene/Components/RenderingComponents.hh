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

#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/Font.hh>
#include <MediaPlayer/Video/VideoPlayer.hh>

#include <Scene/Components/DecalComponent.hh>
#include <Scene/GeometryChanges.hh>
#include <Scene/SceneCamera.hh>

#include <Text/TextLayout.hh>
#include <Text/TextStyle.hh>
#include <Text/Utility.hh>

namespace mikoto::graphics {
    class ISceneRenderer;
}

namespace mikoto::scene {
    class World;
    class CameraComponent;

    /** The material of the actor's mesh. */
    class MaterialComponent : public GeometryChangeSource {
    public:
        /** Is internal is used for material that are part of loaded models */
        explicit MaterialComponent( material::MaterialHandle mat =
                                        material::MaterialHandle::CreateEmpty(),
            bool isInternal = true );

        MKT_PUSH_DEFAULT_MOVE_AND_COPY( MaterialComponent );

        auto SetIsInternal( bool value ) -> void;
        auto SetMaterial( material::MaterialHandle mat ) -> void;

        MKT_NODISCARD auto HasMaterial() const -> bool;
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;

        /** Borrow for render gathering without incrementing the reference count. */
        MKT_NODISCARD auto GetMaterialReference() const -> const material::MaterialHandle &;
        MKT_NODISCARD auto IsInternal() const -> bool;

        ~MaterialComponent() = default;

    private:
        bool mIsInternalMaterial{ true };

        // Authoring graph ownership belongs to the concrete material asset.
        material::MaterialHandle mMaterial{};
    };

    /**
     * This component will contain the data to render an object, such
     * as vertex buffers, index buffers, although this component won't be visible
     * in the editor UI
     * */
    class MeshComponent : public GeometryChangeSource {
    public:
        /** The decal layers left to the renderer: the default layer for still meshes, none for
         * skinned ones ( decals swim on deforming surfaces ). */
        static constexpr core::u32 kDecalLayersAutomatic{ 0xFFFFFFFFu };

        /** How a mesh decal ( trims, edge wear, road lines ) lies over the surface beneath it. Either way
         * it sits slightly in front in depth, casts no shadow and receives no projected decals. */
        enum class DecalMeshMode : core::u32 {
            eNone,
            eBlended, /**< its whole lit surface, drawn with the transparent ones, whatever its material's alpha mode */
            eBuffer, /**< through the DBuffer: only mDecalMeshChannels of its material change the surface ( raster only ) */
        };

        explicit MeshComponent( asset::ModelHandle model = asset::ModelHandle::CreateEmpty(), core::i32 meshIndex = {} );

        MKT_PUSH_DEFAULT_MOVE_AND_COPY( MeshComponent );

        /** Gives the mesh its model back, or takes it away with an empty one. Which mesh of which file it shows,
         * the transform and the material stay as they are. */
        auto SetResidentModel( const asset::ModelHandle &model ) -> void;

        auto SetMesh( asset::ModelHandle model, core::i32 meshIndex ) -> void;

        auto SetAnimator( core::u64 id ) -> void;

        /** The decal layers this mesh receives ( scene::kDecalLayer* bits ), or kDecalLayersAutomatic. */
        auto SetDecalLayers( core::u32 layers ) -> void;

        auto SetDecalMeshMode( DecalMeshMode mode ) -> void;

        /** The decal channels a DBuffer mesh decal writes ( scene::kDecalChannel* bits ). */
        auto SetDecalMeshChannels( core::u32 channels ) -> void;

        /** Lights see the mesh, cameras don't. For render parts ( World::CreateRenderPart ): scenes don't save it. */
        auto SetShadowOnly( bool value ) -> void;

        /** Other things are drawn in its place, such as the pieces of what broke. Runtime only. */
        auto SetReplaced( bool value ) -> void;

        MKT_NODISCARD auto GetStreamingCenter() const -> const core::float3 &;
        MKT_NODISCARD auto GetStreamingExtent() const -> const core::float3 &;

        MKT_NODISCARD auto GetMeshIndex() const -> core::i32;
        MKT_NODISCARD auto GetModelPath() const -> const filesystem::Path &;

        MKT_NODISCARD auto HasMesh() const -> bool;
        MKT_NODISCARD auto GetMesh() const -> const asset::MeshNode *;

        MKT_NODISCARD auto GetMesh() -> asset::MeshNode *;

        MKT_NODISCARD auto GetModel() -> asset::ModelHandle;
        MKT_NODISCARD auto GetModel() const -> asset::ModelHandle;
        /** Borrowed, without counting a reference. */
        MKT_NODISCARD auto GetModelReference() const -> const asset::ModelHandle &;

        MKT_NODISCARD auto GetName() const -> eastl::string_view;

        MKT_NODISCARD auto IsSkinned() const -> bool;
        MKT_NODISCARD auto HasArmature() const -> bool;

        MKT_NODISCARD auto HasAnimations() const -> bool;

        MKT_NODISCARD auto GetDecalLayers() const -> core::u32;

        MKT_NODISCARD auto IsDecalMesh() const -> bool;
        MKT_NODISCARD auto GetDecalMeshMode() const -> DecalMeshMode;

        MKT_NODISCARD auto GetDecalMeshChannels() const -> core::u32;

        MKT_NODISCARD auto IsShadowOnly() const -> bool;
        MKT_NODISCARD auto IsReplaced() const -> bool;

        ~MeshComponent() = default;

    private:
        // [Internal usage]
        auto ReadStreamingBounds() -> void;

    private:
        core::i32 mMeshIndex{ -1 };
        core::u32 mDecalLayers{ kDecalLayersAutomatic };
        DecalMeshMode mDecalMeshMode{ DecalMeshMode::eNone };
        core::u32 mDecalMeshChannels{ kDecalChannelAll };
        bool mIsShadowOnly{};
        bool mIsReplaced{};

        asset::ModelHandle mModel{};
        core::float3 mStreamingCenter{};
        core::float3 mStreamingExtent{};

        filesystem::Path mPath{};
        std::string mName{};

        // Animator Controlling this mesh
        // We need to make sure the passed animation
        // uses an skeleton that is compatible with the bone IDs of this mesh
        core::u64 mAnimatorID{};
        bool mIsSkinned{ false };
    };

    /** A light: directional, point, spot or area. */
    class LightComponent {
    public:
        explicit LightComponent( graphics::LightType type = graphics::LightType::ePoint );

        LightComponent( const LightComponent &other ) = default;
        LightComponent( LightComponent &&other ) = default;

        auto operator=( const LightComponent &other ) -> LightComponent & = default;
        auto operator=( LightComponent &&other ) -> LightComponent & = default;

        auto SetActiveType( const graphics::LightType type ) -> void;

        MKT_NODISCARD auto IsTypeActive( const graphics::LightType type ) const -> bool;

        MKT_NODISCARD auto GetActiveType() const -> graphics::LightType;

        /** What all kinds share: color, intensity and shadow. Null for a type that has no light of its own. */
        MKT_NODISCARD auto GetActiveLight() -> graphics::LightObject *;

        template<typename T>
        MKT_NODISCARD auto Get() -> T & {
            MKT_BEGIN_PROFILER();
            if constexpr ( std::is_same_v<T, graphics::PointLight> ) {
                return mPointLight;
            }
            else if constexpr ( std::is_same_v<T, graphics::SpotLight> ) {
                return mSpotLight;
            }
            else if constexpr ( std::is_same_v<T, graphics::DirectionalLight> ) {
                return mDirectionalLight;
            }
            else if constexpr ( std::is_same_v<T, graphics::AreaLight> ) {
                return mAreaLight;
            }
            else {
                MKT_STATIC_ASSERT( false, "Unsupported light type in LightComponent::Get()" );
            }
        }

        template<typename T>
        MKT_NODISCARD auto Get() const -> const T & {
            MKT_BEGIN_PROFILER();
            if constexpr ( std::is_same_v<T, graphics::PointLight> ) {
                return mPointLight;
            }
            else if constexpr ( std::is_same_v<T, graphics::SpotLight> ) {
                return mSpotLight;
            }
            else if constexpr ( std::is_same_v<T, graphics::DirectionalLight> ) {
                return mDirectionalLight;
            }
            else if constexpr ( std::is_same_v<T, graphics::AreaLight> ) {
                return mAreaLight;
            }
            else {
                MKT_STATIC_ASSERT( false, "Unsupported light type in LightComponent::Get()" );
            }
        }

        ~LightComponent() = default;

    private:
        graphics::SpotLight mSpotLight{};
        graphics::PointLight mPointLight{};
        graphics::AreaLight mAreaLight{};
        graphics::DirectionalLight mDirectionalLight{};

        graphics::LightType mType{ graphics::LightType::ePoint };
    };

    /**
     * Plays a video on the actor's mesh. Copies carry authoring settings; each scene instance owns
     * its own playback and player. The surface material stays the screen's own ( glass, bezel );
     * the video material says how the picture shows on it.
     */
    /** A video on the actor's mesh: the clip, how it plays and the material that shows it. VideoScreen
     * plays it. The revision changes with any of them. */
    class VideoComponent : public core::RevisionTracked {
    public:
        auto SetClip( const asset::AssetRef<asset::VideoClip> &clip ) -> void;
        auto SetPlaybackSettings( const mediaplayer::PlaybackSettings &settings ) -> void;
        /** A video material file ( .mktmtl, Type VideoMaterial ); empty uses the built-in default. */
        auto SetMaterialAsset( const filesystem::Path &path ) -> void;

        MKT_NODISCARD auto GetClip() const -> const asset::AssetRef<asset::VideoClip> &;
        MKT_NODISCARD auto GetPlaybackSettings() const -> const mediaplayer::PlaybackSettings &;
        MKT_NODISCARD auto GetMaterialAsset() const -> const filesystem::Path &;

    private:
        mediaplayer::PlaybackSettings mPlaybackSettings{};
        asset::AssetRef<asset::VideoClip> mClip{};
        filesystem::Path mMaterialAsset{};
    };

    /** How a camera's texture is drawn. */
    enum class TextureRenderPath {
        eRasterization,
        ePathTracing,
    };

    /** Shows what an actor's camera sees on this actor's mesh, as a video would: the video material says
     * how the picture shows. TextureCapture draws it. The revision changes with the settings. */
    class TextureRenderComponent final : public core::RevisionTracked {
    public:
        static constexpr core::u32 kMaxFrameRate{ 120 };

    public:
        auto SetCameraEntityID( core::u64 entityID ) -> void;
        /** Pictures a second, 1 to kMaxFrameRate. */
        auto SetFrameRate( core::u32 rate ) -> void;
        auto SetRenderPath( TextureRenderPath path ) -> void;
        /** A video material file ( .mktmtl, Type VideoMaterial ); empty uses the built-in default. */
        auto SetMaterialAsset( const filesystem::Path &path ) -> void;
        auto SetResolution( rhi::RenderResolution resolution ) -> void;

        MKT_NODISCARD auto GetCameraEntityID() const -> core::u64;
        MKT_NODISCARD auto GetFrameRate() const -> core::u32;
        MKT_NODISCARD auto GetRenderPath() const -> TextureRenderPath;
        MKT_NODISCARD auto GetMaterialAsset() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetResolution() const -> rhi::RenderResolution;

    private:
        core::u64 mCameraEntityID{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        TextureRenderPath mRenderPath{ TextureRenderPath::eRasterization };
        core::u32 mFrameRate{ 30 };

        filesystem::Path mMaterialAsset{};
    };

    /** A camera. The main one shows the game. */
    class CameraComponent {
    public:
        explicit CameraComponent( platform::IWindow *window = nullptr );

        CameraComponent( const CameraComponent &other ) = default;
        CameraComponent( CameraComponent &&other ) = default;

        auto operator=( const CameraComponent &other ) -> CameraComponent & = default;
        auto operator=( CameraComponent &&other ) -> CameraComponent & = default;

        /** Whether the game may be seen through it. */
        auto SetMainCamera( bool main ) -> void;
        /** Of the active main cameras the one with the highest shows the game. */
        auto SetPriority( core::i32 priority ) -> void;
        /** The seconds the view takes to come over to this camera when it is chosen; 0 cuts. */
        auto SetBlendTime( core::f32 seconds ) -> void;
        auto SetSkyboxBlur( float value ) -> void;
        auto SetFixedAspectRatio( bool value ) -> void;

        auto SetClearFlags( CameraClearFlags bg ) -> void;
        auto SetClearColor( const rhi::Color &color ) -> void;

        auto OnViewportResize( core::f32 width, core::f32 height ) -> void;

        MKT_NODISCARD auto HasCamera() const -> bool;
        MKT_NODISCARD auto IsMainCamera() const -> bool;
        MKT_NODISCARD auto GetPriority() const -> core::i32;
        MKT_NODISCARD auto GetBlendTime() const -> core::f32;

        MKT_NODISCARD auto GetCamera() -> SceneCamera &;
        MKT_NODISCARD auto GetCamera() const -> const SceneCamera &;

        MKT_NODISCARD auto IsAspectRatioFixed() const -> bool;

        MKT_NODISCARD auto GetClearFlags() const -> CameraClearFlags;

        MKT_NODISCARD auto GetClearColor() const -> rhi::Color;

        MKT_NODISCARD auto GetSkyboxBlur() const -> float;

        ~CameraComponent() = default;

    private:
        // Background and clear colour live in the camera's CameraLook.
        core::Ref<scene::SceneCamera> mCamera{};

        bool mMainCam{ true };
        core::i32 mPriority{};
        core::f32 mBlendTime{};
        bool mFixedAspectRatio{ false };
    };

    /** Which side lines start at. */
    enum class TextAlignment { eLeft,
        eCenter,
        eRight };

    /** Text in the world or on the screen. */
    class TextComponent {
    public:
        static constexpr core::f32 kMaxBackgroundPadding{ 64.0f };

        explicit TextComponent() = default;

        TextComponent( eastl::string_view textContent, float size, float spacing, bool isWorld );

        TextComponent( const TextComponent &other ) = default;
        TextComponent( TextComponent &&other ) = default;

        auto operator=( const TextComponent &other ) -> TextComponent & = default;
        auto operator=( TextComponent &&other ) -> TextComponent & = default;

        auto SetFont( graphics::FontHandle font ) -> void;

        auto SetCamera( const Camera *camera ) -> void;

        auto SetIsWorldText( bool value ) -> void;

        /** Its colour, outline, shadow and glow, with lengths kept in the ranges of TextStyle.hh. */
        auto SetStyle( const text::TextStyle &style ) -> void;

        /** World text only: its letters cast shadows. */
        auto SetCastShadows( bool value ) -> void;

        /** World text only: how thick its letters are, in metres; 0 is flat. Thick letters are meshes with
         * materials of their own, so the colour, outline, shadow, glow and text material don't apply. */
        auto SetDepth( core::f32 depth ) -> void;

        /** How wide the slanted edge of thick letters is, in metres; narrowed where strokes are thinner. */
        auto SetBevel( core::f32 bevel ) -> void;

        /** The surfaces of thick letters; null uses a plain one in the text's colour. */
        auto SetFrontMaterial( material::MaterialHandle material ) -> void;
        auto SetSideMaterial( material::MaterialHandle material ) -> void;

        /** A rounded card behind screen text; zero alpha draws none. */
        auto SetBackground( const core::float4 &color ) -> void;
        auto SetBackgroundPadding( core::f32 pixels ) -> void;
        auto SetMaterial( core::Ref<material::TextMaterial> material ) -> void;

        auto SetLineSpacing( float value ) -> void;
        auto SetAlignment( TextAlignment value ) -> void;

        auto SetSize( float value ) -> void;
        auto SetSpacing( float value ) -> void;
        auto SetSize( const float value, bool world ) -> void;
        auto SetSpacing( const float value, bool world ) -> void;

        auto SetContents( const eastl::string_view content ) -> void;

        template<typename... Args>
        auto SetColor( Args &&...args ) -> void {
            MKT_BEGIN_PROFILER();
            mStyle.mColor = core::float4{ eastl::forward<Args>( args )... };
        }

        MKT_NODISCARD auto HasFont() const -> bool;
        MKT_NODISCARD auto IsWorldText() const -> bool;
        MKT_NODISCARD auto GetCamera() const -> const Camera *;

        MKT_NODISCARD auto GetColor() const -> const core::float4 &;
        MKT_NODISCARD auto GetFont() const -> const graphics::Font *;
        MKT_NODISCARD auto GetFontHandle() const -> graphics::FontHandle;

        MKT_NODISCARD auto GetMaterial() const -> core::Ref<material::TextMaterial>;

        MKT_NODISCARD auto GetRenderColor() const -> core::float4;

        MKT_NODISCARD auto GetStyle() const -> const text::TextStyle &;

        /** The style with the material's colour in it. */
        MKT_NODISCARD auto GetRenderStyle() const -> text::TextStyle;

        /** How the text is laid out: y up in the world, down on the screen. */
        MKT_NODISCARD auto GetLayoutOptions() const -> text::LayoutOptions;

        MKT_NODISCARD auto GetDepth() const -> core::f32;
        MKT_NODISCARD auto GetBevel() const -> core::f32;
        MKT_NODISCARD auto IsCastingShadows() const -> bool;
        MKT_NODISCARD auto GetFrontMaterial() const -> const material::MaterialHandle &;
        MKT_NODISCARD auto GetSideMaterial() const -> const material::MaterialHandle &;

        /** Whether its letters are meshes: world text with a depth. */
        MKT_NODISCARD auto IsExtruded() const -> bool;

        MKT_NODISCARD auto GetSize() const -> float;
        MKT_NODISCARD auto GetSpacing() const -> float;
        MKT_NODISCARD auto GetLineSpacing() const -> float;
        MKT_NODISCARD auto GetSize( bool world ) const -> float;
        MKT_NODISCARD auto GetAlignment() const -> TextAlignment;
        MKT_NODISCARD auto GetSpacing( bool world ) const -> float;
        MKT_NODISCARD auto GetBackgroundPadding() const -> core::f32;
        MKT_NODISCARD auto GetBackground() const -> const core::float4 &;
        MKT_NODISCARD auto GetScreenPlacement() -> text::ScreenPlacement &;
        MKT_NODISCARD auto GetScreenPlacement() const -> const text::ScreenPlacement &;

        MKT_NODISCARD auto GetContents() const -> const eastl::string &;
        MKT_NODISCARD auto GetUnicodeContents() const -> const text::UnicodeString &;

        MKT_NODISCARD static auto GetMinLetterSpacing() -> float;
        MKT_NODISCARD static auto GetMaxLetterSpacing() -> float;

        MKT_NODISCARD static auto GetMinLetterSize() -> float;
        MKT_NODISCARD static auto GetMaxLetterSize() -> float;

    private:
        graphics::FontHandle mFont{};
        const Camera *mCamera{ nullptr };

        // Preserve UTF-8 for editing/serialization
        // and decode only on edits.
        eastl::string mTextContent{};
        text::UnicodeString mStringContent{};

        text::TextStyle mStyle{ .mColor = { 1.0f, 1.0f, 0.4f, 1.0f } };
        core::Ref<material::TextMaterial> mMaterial{};

        // Letters as solid things.
        core::f32 mDepth{};
        core::f32 mBevel{};
        material::MaterialHandle mFrontMaterial{};
        material::MaterialHandle mSideMaterial{};
        bool mCastsShadows{};

        core::f32 mWorldSize{ 1.0f };

        core::f32 mWorldSpacing{};
        core::f32 mScreenSpacing{};
        core::f32 mLineSpacing{ 1.0f };
        core::f32 mScreenSize{ 32.0f };

        core::float4 mBackground{ 0, 0, 0, 0 };
        core::f32 mBackgroundPadding{ 10.0f };

        text::ScreenPlacement mScreenPlacement{};

        TextAlignment mAlignment{ TextAlignment::eLeft };

        bool mIsWorldText{ false };
    };

    /** Spatial post-processing policy. Material assets stay reusable; placement,
     *  priority and exposure overrides belong to the scene instance.
     */
    class PostProcessVolumeComponent {
    public:
        explicit PostProcessVolumeComponent( material::MaterialHandle material = {} );

        auto SetSceneMaterialEntityID( core::u64 entityID ) -> void;
        auto SetMaterial( material::MaterialHandle material ) -> void;
        auto SetSettings( const PostProcessVolumeSettings &settings ) -> void;

        MKT_NODISCARD auto GetSceneMaterialEntityID() const -> core::u64;
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;
        MKT_NODISCARD auto GetSettings() const -> const PostProcessVolumeSettings &;

    private:
        PostProcessVolumeSettings mSettings{};
        material::MaterialHandle mMaterial{};
        core::u64 mSceneMaterialEntityID{};
    };

    /** Runs a material over a camera's picture. */
    class PostProcessMaterialComponent {
    public:
        explicit PostProcessMaterialComponent( material::MaterialHandle material = {} );

        PostProcessMaterialComponent( const PostProcessMaterialComponent &other ) = default;
        PostProcessMaterialComponent( PostProcessMaterialComponent &&other ) = default;

        auto operator=( const PostProcessMaterialComponent &other ) -> PostProcessMaterialComponent & = default;
        auto operator=( PostProcessMaterialComponent &&other ) -> PostProcessMaterialComponent & = default;

        auto SetCameraEntityID( core::u64 id ) -> void;
        auto SetMaterial( material::MaterialHandle material ) -> void;

        MKT_NODISCARD auto GetCameraEntityID() const -> core::u64;
        MKT_NODISCARD auto GetMaterial() const -> material::MaterialHandle;

        ~PostProcessMaterialComponent() = default;

    private:
        core::u64 mCameraEntityID{};
        material::MaterialHandle mMaterial{};
    };

    /** What the sky is. */
    enum class SkyLightSource : core::u32 {
        eAtmosphere, /**< air lit by the sun ( World::GetAtmosphereSettings ) */
        ePicture,    /**< a panorama or six faces ( SkyLightComponent::GetPicture ) */
        eNone,       /**< nothing to see, and no light from it */
        eCount,
    };

    /** The scene's sky, and the light from it. Of several, the active one with the lowest GUID counts ( World::GetSkyLight ). */
    class SkyLightComponent final {
    public:
        auto SetEnabled( bool enabled ) -> void;
        auto SetSource( SkyLightSource source ) -> void;
        auto SetIntensity( core::f32 intensity ) -> void;
        auto SetOcclusionEnabled( bool enabled ) -> void;
        auto SetOcclusionDistance( core::f32 distance ) -> void;
        auto SetOcclusionSamplesPerFrame( core::u32 samples ) -> void;
        auto SetPicture( material::MaterialHandle material ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetIntensity() const -> core::f32;
        MKT_NODISCARD auto IsOcclusionEnabled() const -> bool;
        MKT_NODISCARD auto GetSource() const -> SkyLightSource;
        MKT_NODISCARD auto GetOcclusionDistance() const -> core::f32;
        MKT_NODISCARD auto GetOcclusionSamplesPerFrame() const -> core::u32;

        /** A SkyboxMaterial, kept while the source is another one. */
        MKT_NODISCARD auto GetPicture() const -> material::MaterialHandle;

    private:
        bool mEnabled{ true }; /**< Whether it lights the scene; it shows either way. */
        SkyLightSource mSource{ SkyLightSource::eAtmosphere };
        core::f32 mIntensity{ 1.0f };

        // Occlusion.
        bool mOcclusionEnabled{ true };
        core::f32 mOcclusionDistance{ 50.0f };
        core::u32 mOcclusionSamplesPerFrame{ 2 };

        material::MaterialHandle mPicture{};
    };

    /** A user interface made of widgets, on the screen or in the world. */
    class CanvasComponent {
    public:
        explicit CanvasComponent( const scene::Camera *camera = nullptr );

        CanvasComponent( const CanvasComponent &other ) = default;
        CanvasComponent( CanvasComponent &&other ) = default;

        auto operator=( const CanvasComponent &other ) -> CanvasComponent & = default;
        auto operator=( CanvasComponent &&other ) -> CanvasComponent & = default;

        MKT_NODISCARD auto GetCanvas() -> graphics::Canvas &;
        MKT_NODISCARD auto GetCanvas() const -> const graphics::Canvas &;

        ~CanvasComponent() = default;

    private:
        graphics::Canvas mCanvas{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_RENDERING_COMPONENTS_HH
