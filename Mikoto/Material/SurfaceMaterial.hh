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

#ifndef MIKOTO_MATERIAL_SURFACE_MATERIAL_HH
#define MIKOTO_MATERIAL_SURFACE_MATERIAL_HH

#include <chrono>
#include <filesystem>
#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unordered_map.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

#include <Material/AnimeSurface.hh>
#include <Material/ColorGradient.hh>
#include <Material/Material.hh>
#include <Material/OpenPbr.hh>
#include <Material/Graph/MaterialGraphState.hh>

#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::material {

    /** What opacity does: nothing, cut out, or let shine through. */
    enum class AlphaMode {
        eOpaque,
        eMask,
        eBlend,
        eCount,
    };

    /**
     * What a texture supplies to an OpenPBR surface. Each multiplies its parameter; channel
     * conventions follow glTF's extensions so imported textures bind as they are:
     * - eBaseColor, eSpecularColor, eFuzzColor and eEmission: sRGB colour; base colour's alpha is opacity.
     * - eMetalnessRoughness: green is specular_roughness, blue base_metalness ( glTF's packing ); red and green in
     *   a texture of two channels.
     * - eMetalness and eRoughness: red, for the separate maps FBX and OBJ assets carry.
     * - eSpecularWeight and eFuzzRoughness: alpha ( KHR_materials_specular, KHR_materials_sheen ); the first one is
     *   in red in a texture without alpha.
     * - eCoatWeight and eTransmissionWeight: red; eCoatRoughness: green ( KHR_materials_clearcoat ).
     * - eThinFilmThickness: green scales thin_film_thickness ( KHR_materials_iridescence's ).
     * - eOcclusion: red; raster ambient occlusion only, not part of OpenPBR.
     * - eHeight: red; bump, parallax or displacement ( HeightMappingSettings ).
     * - eLightMap: for the anime model. Red scales its highlight and blue the highlight's size; green pushes toward
     *   light or shade, 0.5 does neither; alpha chooses one of the four shadow tints.
     * - eFaceShadow: red, for the anime model's faces: ( 1 - cos( a ) ) / 2 for the angle a, between where the head looks
     *   and light from its left, at which the shade reaches the texel. Mirrored for light from the right, or green if
     *   AnimeSettings::mFaceMapHasBothSides says so.
     * Anything packed differently goes through the material graph.
     */
    enum class MapType {
        eInvalid = -1,

        eBaseColor,
        eMetalnessRoughness,
        eMetalness,
        eRoughness,
        eSpecularWeight,
        eSpecularColor,
        eNormal,
        eCoatWeight,
        eCoatRoughness,
        eCoatNormal,
        eFuzzColor,
        eFuzzRoughness,
        eTransmissionWeight,
        eThinFilmThickness,
        eEmission,
        eOcclusion,
        eHeight,
        eLightMap,
        eFaceShadow,

        eCount,
    };

    inline constexpr core::usize kMapTypeCount{ static_cast<core::usize>( MapType::eCount ) };

    /** The role's name in material files ( "BaseColor" ), and back; eInvalid for an unknown name. */
    MKT_NODISCARD auto GetMapTypeName( MapType type ) -> core::cstr;
    MKT_NODISCARD auto GetMapTypeFromName( eastl::string_view name ) -> MapType;

    /** What the numbers of a role's texture mean, which decides how it is loaded. */
    MKT_NODISCARD auto GetTextureKind( MapType type ) -> asset::TextureKind;

    /** How a material loads a role's file, for those who load it ahead of the material. */
    MKT_NODISCARD auto GetTextureLoad( MapType type, const filesystem::Path &path ) -> asset::TextureLoadDescription;

    /**
     * How a surface is shaded. OpenPBR is the physical model both renderers evaluate; the others
     * are raster looks outside it ( the path tracer shades them with their OpenPBR parameters ).
     */
    enum class SurfaceModel {
        eOpenPbr,
        eToon, /**< soft two-tone threshold */
        eFlat, /**< faceted normals */
        eCell, /**< discrete light bands */
        eUnlit, /**< the picture shows the base color as it is, whatever the light and the exposure ( KHR_materials_unlit ) */
        eAnime, /**< a drawn character: one crisp edge between light and tinted shade ( AnimeSettings ) */

        eCount,
    };

    /** Checkered fields, or a grid of thin lines, over the base color. The cells are in world space, so they keep their size when
     *  meshes with the same material are scaled. */
    struct CheckerboardSettings {
        bool mEnabled{};
        bool mHasSmallSquares{}; /**< cells in two shades of color A, divided by faint lines, beside the lines of color B */
        core::f32 mCellSize{ 1.0f };
        core::float3 mColorA{ 10.0f / 255.0f, 11.0f / 255.0f, 11.0f / 255.0f };   /**< #0A0B0B */
        core::float3 mColorB{ 105.0f / 255.0f, 117.0f / 255.0f, 125.0f / 255.0f }; /**< #69757D */
        core::float3 mOffset{};
        core::f32 mLineWidth{}; /**< in metres: lines of color B between fields of color A; 0 makes a checkerboard */

        /** As shaders tell them apart: 0 without a pattern, 1 with one, 2 with small squares in it. */
        MKT_NODISCARD constexpr auto GetKind() const -> core::f32 {
            return mEnabled ? ( mHasSmallSquares ? 2.0f : 1.0f ) : 0.0f;
        }
    };

    /**
     * Dimensions are mesh-local metres. Bark and leaves sharing a tree use the
     * same height/root so their main bend remains continuous at branch joints.
     */
    struct FoliageWindSettings {
        bool mEnabled{};

        /** Size of the plant, for how much its parts sway. */
        core::f32 mHeight{ 10.0f };
        core::f32 mRootHeight{};

        // How far each part moves.
        core::f32 mTrunkBend{ .035f };
        core::f32 mBranchMotion{ .12f };
        core::f32 mLeafFlutter{ .025f };

        core::f32 mFrequency{ 1.0f };
    };

    /** What a height texture does. */
    enum class HeightMappingMode : core::u32 {
        eNone,
        eBump,
        eParallax,
        eDisplacement
    };

    /** How a height texture gives a surface depth. */
    struct HeightMappingSettings {
        HeightMappingMode mMode{ HeightMappingMode::eNone };

        core::f32 mScale{ 0.05f }; /**< Mesh-local distance; parallax uses texture space. */
        core::f32 mMidlevel{ 0.5f };
        core::u32 mSteps{ 32 }; /**< The UV set is the eHeight role's ( SurfaceMaterial::GetUvSet ). */
    };

    /** The raster looks' controls. Toon uses a soft threshold; cell shading uses discrete bands. */
    struct SurfaceShadingSettings {
        core::f32 mToonThreshold{ 0.5f };
        core::f32 mToonSoftness{ 0.05f };
        core::i32 mCellBands{ 4 };
        core::float3 mContourColor{ 0.015f };
        core::f32 mContourWidth{ 2.0f }; /**< Screen pixels; zero disables the silhouette. */

        MKT_NODISCARD auto operator==( const SurfaceShadingSettings & ) const -> bool = default;
    };

    /**
     * A measured metal ( Mikoto's extension to OpenPBR ): when enabled the path tracer uses the exact
     * conductor Fresnel of this complex index at representative RGB wavelengths instead of F82-tint,
     * for reference metals and spectral renders. Raster keeps F82-tint from base and specular colour.
     */
    struct MeasuredConductor {
        bool mEnabled{};
        core::float3 mEta{ 0.15f };
        core::float3 mK{ 3.5f };

        MKT_NODISCARD auto operator==( const MeasuredConductor & ) const -> bool = default;
    };

    /** What the raster renderer makes of OpenPBR's subsurface, whose radius and color say how far light spreads. */
    struct SubsurfaceSettings {
        core::f32 mStrength{ 1.0f };     /**< 0 lights the surface as if nothing went in */
        core::f32 mTranslucency{ 1.0f }; /**< light through thin parts, such as ears */
        core::f32 mThickness{};          /**< metres; 0 measures it in the lights' shadow maps */

        MKT_NODISCARD auto operator==( const SubsurfaceSettings & ) const -> bool = default;
    };

    /**
     * KHR_texture_transform
     * Per texture, because colour, normal and occlusion maps may share an image
     * or UV set while using different atlas regions/tiling. Rotation is radians.
     * https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_transform
     */
    struct TextureTransform {
        core::float2 mOffset{};
        core::float2 mScale{ 1.0f };
        core::f32 mRotation{};
    };

    /** The two rows that turn ( u, v, 1 ) into where the texture is read ( KHR_texture_transform ). */
    MKT_NODISCARD auto GetTextureTransformRows( const TextureTransform &transform ) -> eastl::array<core::float4, 2>;

    /** A texture of a surface material and how it lies on the surface. */
    struct PBRMap {
        renderer::rhi::TextureHandle mTexture{};
        MapType mMapType{ MapType::eInvalid };
        TextureTransform mTransform{};
        core::i32 mUvSet{};
    };

    /** Everything a surface material starts with: OpenPBR's parameters and Mikoto's extensions. */
    struct SurfaceMaterialDescription {
        eastl::string mName{};

        OpenPbrParameters mOpenPbr{};
        SurfaceModel mModel{ SurfaceModel::eOpenPbr };
        SurfaceShadingSettings mShading{};
        bool mBecomesAnime{}; /**< SurfaceMaterial::MakeAnime, once the material is there */
        MeasuredConductor mConductor{};

        AlphaMode mAlphaMode{ AlphaMode::eOpaque };
        core::f32 mAlphaCutoff{ 0.5f };
        bool mDoubleSided{};
        bool mEmissionFollowsExposure{}; /**< SurfaceMaterial::SetEmissionFollowsExposure */
        bool mIsTransmissionTinted{}; /**< SurfaceMaterial::SetTransmissionTinted */
        bool mHasHardPixels{}; /**< SurfaceMaterial::SetHardPixels */

        core::f32 mNormalScale{ 1.0f };
        core::f32 mCoatNormalScale{ 1.0f };
        core::f32 mOcclusionStrength{ 1.0f };

        CheckerboardSettings mCheckerboard{};
        FoliageWindSettings mFoliageWind{};
        ColorGradientSettings mColorGradient{};

        /**
         * One image may supply several map roles. Preserve every binding while the
         * asset factory shares the underlying image resource.
         */
        eastl::vector<eastl::pair<filesystem::Path, PBRMap>> mTextureBindings{};
    };

    /**
     * Every decal channel a surface can take: colour, normal, roughness, metallic, occlusion and
     * emission, one bit each in that order ( scene::kDecalChannel* in Scene/Components/DecalComponent.hh ).
     */
    inline constexpr core::u32 kDecalChannelsAll{ ( 1u << 6 ) - 1 };

    /** SurfaceMaterial::GetPorosity: rough surfaces soak up water, smooth ones don't. */
    inline constexpr core::f32 kAutomaticPorosity{ 2.0f };

    /**
     * The material file's version: 3 holds OpenPBR's parameters; older files are
     * migrated by a script outside the engine.
     */
    inline constexpr core::i32 kSurfaceMaterialVersion{ 3 };

    /** What meshes are made of: OpenPBR's parameters, a texture for each, and the shading model. */
    class SurfaceMaterial final : public IMaterial, public core::RevisionTracked {
    public:
        explicit SurfaceMaterial( eastl::string_view name = "OpenPBR" );
        explicit SurfaceMaterial( const SurfaceMaterialDescription &description );

        SurfaceMaterial( const SurfaceMaterial &other );

        /** ISerializable */
        auto Deserialize( const filesystem::Path &filename ) -> void override;
        auto Serialize( const filesystem::Path &filename ) const -> void override;
        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        auto SetCompressionEnabled( bool enabled ) -> void override;

        /** Takes back the values that CaptureSnapshot gave. */
        auto RestoreSnapshot( eastl::string_view snapshot ) -> void;

        // ===============================
        // OpenPBR and the shading model
        // ===============================
        auto SetOpenPbr( const OpenPbrParameters &parameters ) -> void;

        auto SetModel( SurfaceModel model ) -> void;

        auto SetShading( const SurfaceShadingSettings &settings ) -> void;
        /** Shown by SurfaceModel::eAnime alone. */
        auto SetAnime( const AnimeSettings &settings ) -> void;
        /**
         * Turns it into the drawn look: the part is guessed from the name. A picture that glows, as such models often come,
         * becomes the base color.
         */
        auto MakeAnime() -> void;
        /** Whether it knows which part of a character it is. A model that was only switched over doesn't, and needs MakeAnime. */
        MKT_NODISCARD auto HasAnimeSettings() const -> bool;

        auto SetConductor( const MeasuredConductor &conductor ) -> void;

        /** Presets fill the same editable OpenPBR parameters; they are not models. */
        auto ApplyConductorPreset( core::u32 preset ) -> void;
        auto ApplyDielectricPreset( core::u32 preset ) -> void;
        auto ApplySubsurfacePreset( core::u32 preset ) -> void;

        /** Skin with its two highlights: a soft one and, from its oily film, a sharp one. */
        auto ApplySkinPreset() -> void;

        /** A wet cornea over the graph's Eye node; a graph the material already has stays. */
        auto ApplyEyePreset() -> void;

        /** Raster's screen-space diffusion; invalidates uploaded material data. */
        auto SetSubsurface( const SubsurfaceSettings &settings ) -> void;

        // ===============================
        // Coverage and surface detail
        // ===============================
        auto SetAlphaMode( AlphaMode mode ) -> void;
        auto SetAlphaCutoff( core::f32 cutoff ) -> void;
        auto SetDoubleSided( bool value ) -> void;

        /** Raster draws a blended surface over the picture after depth of field, so it stays sharp. */
        auto SetDrawnAfterDepthOfField( bool value ) -> void;

        auto SetNormalScale( core::f32 value ) -> void;
        auto SetCoatNormalScale( core::f32 value ) -> void;
        auto SetOcclusionStrength( core::f32 value ) -> void;

        auto SetHeightMapping( HeightMappingSettings settings ) -> void;
        auto SetFoliageWind( const FoliageWindSettings &settings ) -> void;
        auto SetCheckerboard( const CheckerboardSettings &settings ) -> void;
        auto SetColorGradient( const ColorGradientSettings &settings ) -> void;

        /** The decal channels this material takes ( scene::kDecalChannel* bits, Unreal's Decal Response ):
         * decals change only these on its surfaces, in every renderer. All by default; none refuses decals. */
        auto SetDecalChannels( core::u32 channels ) -> void;

        /** Whether rain wets it and snow stays on it. */
        auto SetIsWeatherReceiver( bool value ) -> void;
        /** How much water it soaks up, which makes it darker: 0 like glazed tiles, 1 like sand, or kAutomaticPorosity. */
        auto SetPorosity( core::f32 value ) -> void;

        auto EnableBloom( bool enable ) -> void;

        /**
         * Whether emission looks the same by day and by night, as unlit colors do, and is left out when the exposure is
         * metered. A radiance of 1 is the white of the picture then, instead of 10,000 nits.
         */
        auto SetEmissionFollowsExposure( bool value ) -> void;

        /**
         * Whether the base color, with its texture, tints the light that passes through, as glTF's transmission does.
         * OpenPBR keeps the two apart. It counts at a transmission depth of zero: with a depth, the color belongs to the
         * inside, which no texture reaches.
         */
        auto SetTransmissionTinted( bool value ) -> void;

        /** Whether its textures keep hard edges between their pixels when they are enlarged, for pixel art. */
        auto SetHardPixels( bool value ) -> void;

        // ===============================
        // Textures
        // ===============================
        auto SetTexture( MapType type, const renderer::rhi::TextureHandle &texture ) -> void;
        auto SetTexture( MapType type, const asset::AssetHandle<asset::Texture> &texture ) -> void;
        auto SetTextureReference( MapType type, const filesystem::Path &path ) -> void;

        /** Takes the texture away; UseTexture only switches it off. */
        auto RemoveTexture( MapType type ) -> void;

        /** Switches a texture on or off without losing it. */
        auto UseTexture( MapType type, bool use = true ) -> void;

        /** Loads the textures while the material is in use, and lets them go some time after the last use. */
        auto UpdateTextureResidency( bool wanted = true ) -> void;

        /**
         * Says how large the picture needs the textures, in texels per unit of UV ( asset::Texture::Request ).
         * Whoever draws the material asks every frame; without a request a streamed texture stays small.
         */
        auto RequestTextures( core::u32 size = asset::Texture::kWholeSize ) -> void;

        /** The UV set ( 0 or 1 ) a role reads. */
        auto SetUvSet( MapType type, core::i32 set ) -> void;

        auto SetUvTransform( const core::float4 &transform ) -> void;
        auto SetTextureTransform( MapType type, const TextureTransform &transform ) -> void;

        /** IMaterial */
        auto ApplyGraph() -> void override;
        auto SetName( eastl::string_view newName ) -> void override;

        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        /** The properties and graph as text, for editor undo; RestoreSnapshot applies it in place. */
        MKT_NODISCARD auto CaptureSnapshot() const -> eastl::string;

        /**
         * What makes two materials interchangeable: every property but the name, the graph and each
         * texture's file.
         * Materials with equal keys can share one material. Empty when this one can't be compared: a
         * texture with no file ( embedded in a model ) could differ while looking the same here.
         */
        MKT_NODISCARD auto GetSharingKey() const -> eastl::string;

        MKT_NODISCARD auto GetOpenPbr() const -> const OpenPbrParameters &;

        MKT_NODISCARD auto GetModel() const -> SurfaceModel;

        MKT_NODISCARD auto GetShading() const -> const SurfaceShadingSettings &;
        MKT_NODISCARD auto GetAnime() const -> const AnimeSettings &;

        MKT_NODISCARD auto GetConductor() const -> const MeasuredConductor &;

        MKT_NODISCARD auto GetSubsurface() const -> const SubsurfaceSettings &;

        MKT_NODISCARD auto IsOpaque() const -> bool;
        MKT_NODISCARD auto IsDoubleSided() const -> bool;
        MKT_NODISCARD auto IsTransparent() const -> bool;
        MKT_NODISCARD auto GetAlphaMode() const -> AlphaMode;
        MKT_NODISCARD auto GetAlphaCutoff() const -> core::f32;

        MKT_NODISCARD auto IsDrawnAfterDepthOfField() const -> bool;

        MKT_NODISCARD auto GetNormalScale() const -> core::f32;
        MKT_NODISCARD auto GetCoatNormalScale() const -> core::f32;
        MKT_NODISCARD auto GetOcclusionStrength() const -> core::f32;

        MKT_NODISCARD auto GetHeightImage() const -> asset::ImageHandle;
        MKT_NODISCARD auto GetFoliageWind() const -> const FoliageWindSettings &;
        MKT_NODISCARD auto GetCheckerboard() const -> const CheckerboardSettings &;
        MKT_NODISCARD auto GetHeightMapping() const -> const HeightMappingSettings &;
        MKT_NODISCARD auto GetColorGradient() const -> const ColorGradientSettings &;

        MKT_NODISCARD auto GetDecalChannels() const -> core::u32;

        MKT_NODISCARD auto IsWeatherReceiver() const -> bool;
        MKT_NODISCARD auto GetPorosity() const -> core::f32;

        MKT_NODISCARD auto IsBloomy() const -> bool;
        MKT_NODISCARD auto DoesEmissionFollowExposure() const -> bool;
        MKT_NODISCARD auto IsTransmissionTinted() const -> bool;
        MKT_NODISCARD auto HasHardPixels() const -> bool;

        MKT_NODISCARD auto HasTexture( MapType type ) const -> bool;

        /** Whether some of its textures come and go, or change their size while it is in use. */
        MKT_NODISCARD auto HasStreamedTextures() const -> bool;

        /** The size a texture that just grew may show for a moment ( asset::Texture::GetFadeSize ). */
        MKT_NODISCARD auto GetTextureFadeSize( MapType type ) const -> core::f32;

        /** How many levels the picture misses of the texture that is furthest behind; nothing without streamed ones. */
        MKT_NODISCARD auto GetMissingTextureLevels() const -> eastl::optional<core::u32>;
        MKT_NODISCARD auto IsTextureUsed( MapType type ) const -> bool;
        MKT_NODISCARD auto GetTexturePath( MapType type ) const -> filesystem::Path;
        MKT_NODISCARD auto GetTexture( MapType type ) const -> renderer::rhi::TextureHandle;

        MKT_NODISCARD auto GetUvSet( MapType type ) const -> core::i32;

        MKT_NODISCARD auto GetUvTransform() const -> const core::float4 &;
        MKT_NODISCARD auto GetTextureTransform( MapType type ) const -> const TextureTransform &;
        MKT_NODISCARD auto GetTextureTransformRows( MapType type ) const -> eastl::array<core::float4, 2>;

        /** The kOpenPbrFeature* bits the material can show, textures and the graph included. */
        MKT_NODISCARD auto GetFeatures() const -> core::u32;

        MKT_NODISCARD auto GetName() const -> const eastl::string & override;
        MKT_NODISCARD auto GetGraph() -> graph::MaterialGraphState * override;
        MKT_NODISCARD auto GetGraph() const -> const graph::MaterialGraphState * override;

        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path &;

        ~SurfaceMaterial() override = default;

    private:
        // [Internal types]

        // Textures provide the image data; samplers define how it is read. Streamed textures keep
        // their reference so residency can drop and reload them ( UpdateTextureResidency ).
        struct StreamedTexture {
            asset::AssetRef<asset::Texture> mReference{};
            asset::AssetHandle<asset::Texture> mRequest{};
        };

        // The file as it was when the material was last written to it.
        struct SavedFile {
            std::filesystem::file_time_type mTime{};
            Revision mRevision{};
        };

    private:
        // [Internal usage]
        auto AssignFrom( SurfaceMaterial &&other ) -> void;
        auto RestoreProperties( const yaml::Node &node ) -> void;

        // Assigns a value and bumps the revision only when it changes.
        template<typename T>
        auto Assign( T &target, const T &value ) -> void {
            if ( !( target == value ) ) {
                target = value;
                BumpRevision();
            }
        }

        /** Whether the file holds the material as it is now, and nobody else has written it since. */
        MKT_NODISCARD auto IsSaved( const filesystem::Path &filename ) const -> bool;

        // YAML is an implementation detail of the ISerializable entry points.
        MKT_NODISCARD auto SerializeProperties( bool includeGraph = true ) const -> yaml::Node;

    private:
        mutable filesystem::Path mSourcePath{};
        mutable eastl::optional<SavedFile> mSaved{};

        eastl::string mName{};
        graph::MaterialGraphState mGraph{ graph::MaterialDomain::eSurface };

        OpenPbrParameters mOpenPbr{};
        SurfaceModel mModel{ SurfaceModel::eOpenPbr };
        SurfaceShadingSettings mShading{};
        AnimeSettings mAnime{};
        MeasuredConductor mConductor{};
        SubsurfaceSettings mSubsurface{};

        // Coverage.
        AlphaMode mAlphaMode{ AlphaMode::eOpaque };
        core::f32 mAlphaCutoff{ 0.5f };

        bool mDoubleSided{};
        bool mDrawnAfterDepthOfField{};

        // Texture strengths.
        core::f32 mNormalScale{ 1.0f };
        core::f32 mCoatNormalScale{ 1.0f };
        core::f32 mOcclusionStrength{ 1.0f };

        CheckerboardSettings mCheckerboard{};
        FoliageWindSettings mFoliageWind{};
        HeightMappingSettings mHeightMapping{};
        ColorGradientSettings mColorGradient{};
        core::u32 mDecalChannels{ kDecalChannelsAll };
        bool mIsWeatherReceiver{ true };
        core::f32 mPorosity{ kAutomaticPorosity };
        bool mBloom{};
        bool mEmissionFollowsExposure{};
        bool mIsTransmissionTinted{};
        bool mHasHardPixels{};

        mutable std::mutex mHeightImageMutex{};
        mutable filesystem::Path mHeightImagePath{};
        mutable asset::ImageHandle mHeightImage{};

        core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        eastl::array<TextureTransform, kMapTypeCount> mTextureTransforms{};
        eastl::array<core::i32, kMapTypeCount> mUvSets{};

        eastl::unordered_map<MapType, StreamedTexture> mStreamedTextures{};
        std::chrono::steady_clock::time_point mLastTextureUse{ std::chrono::steady_clock::now() };
        ankerl::unordered_dense::map<MapType, renderer::rhi::TextureHandle> mTextures{};
        eastl::array<bool, kMapTypeCount> mUseTextures{};
    };

    using SurfaceMaterialHandle = core::Ref<SurfaceMaterial>;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_SURFACE_MATERIAL_HH
