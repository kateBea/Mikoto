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

#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <yaml-cpp/yaml.h>

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

#include <Material/ColorGradient.hh>
#include <Material/Material.hh>
#include <Material/Graph/MaterialGraphState.hh>

#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::material {

    enum class Workflow {
        eMetallicRoughness,
        eSpecularGlossiness,
        eCount,
    };

    enum class AlphaMode {
        eOpaque,
        eMask,
        eBlend,
        eCount,
    };

    enum class MapType {
        eInvalid = -1,

        eDiffuse,
        eBaseColor,
        eNormal,
        eMetallic,
        eRoughness,
        eMetallicRoughness,
        eAmbientOcclusion,
        eEmissive,
        eSpecularGlossiness,
        eClearCoatNormal,
        eHeight,
        eSheenColor,
        eSheenRoughness,
        eSpecularStrength,
        eSpecularColor,
        // Append roles to preserve the numeric IDs stored in existing materials.
        eIridescence,
        eIridescenceThickness,
        eCount,
    };

    // World-space cells keep their size when the same material is used on scaled meshes.
    struct CheckerboardSettings {
        bool mEnabled{};
        core::f32 mCellSize{ 1.0f };
        core::float3 mColorA{ 10.0f / 255.0f, 11.0f / 255.0f, 11.0f / 255.0f };   // #0A0B0B
        core::float3 mColorB{ 105.0f / 255.0f, 117.0f / 255.0f, 125.0f / 255.0f };// #69757D
        core::float3 mOffset{};
    };

    // Dimensions are mesh-local metres. Bark and leaves sharing a tree use the
    // same height/root so their main bend remains continuous at branch joints.
    struct FoliageWindSettings {
        bool mEnabled{};
        core::f32 mHeight{ 10.0f };
        core::f32 mRootHeight{};
        core::f32 mTrunkBend{ .035f };
        core::f32 mBranchMotion{ .12f };
        core::f32 mLeafFlutter{ .025f };
        core::f32 mFrequency{ 1.0f };
    };

    enum class HeightMappingMode : core::u32 {
        eNone,
        eBump,
        eParallax,
        eDisplacement
    };

    struct HeightMappingSettings {
        HeightMappingMode mMode{ HeightMappingMode::eNone };

        core::f32 mScale{ 0.05f };// Mesh-local distance; parallax uses texture space.
        core::f32 mMidlevel{ 0.5f };
        core::u32 mUVSet{};
        core::u32 mSteps{ 32 };
    };

    enum class ShadingModel {
        eDefaultPbr,
        eClearCoat,
        eToonShading,
        eFlatShading,
        eCellShading,
        eSubsurfaceScattering,
        eDielectric,
        eConductor,
        eUnlit,

        eCount,
    };

    /** Shared by water and glass. Absorption color is the fraction of light
     * remaining after traveling attenuationDistance world units inside the medium.
     * Geometry waves belong to WaterSimulationComponent, not the material.
     */
    struct DielectricSettings {
        core::float3 mAttenuationColor{ 1.0f };
        core::f32 mIndexOfRefraction{ 1.5f };
        core::f32 mTransmission{ 1.0f };
        core::f32 mThickness{ 1.0f };
        core::f32 mAttenuationDistance{ 10.0f };
        bool mThinWalled{};
        core::float3 mScattering{};// Homogeneous interior, inverse world units; path tracing only.
        core::f32 mPhaseAnisotropy{};
    };

    /** Complex IOR at representative RGB wavelengths. Path tracing uses exact conductor Fresnel. */
    struct ConductorSettings {
        core::float3 mEta{ 0.15f };
        core::float3 mK{ 3.5f };
    };

    // KHR_materials_specular
    // Dielectric reflection controls for metallic/roughness, independent of the
    // legacy specular/glossiness workflow and the clearcoat/sheen layers.
    // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_specular
    struct SpecularSettings {
        bool mEnabled{};
        core::f32 mFactor{ 1.0f };
        core::float3 mColorFactor{ 1.0f };
        core::i32 mFactorTextureSet{};
        core::i32 mColorTextureSet{};
    };

    // KHR_materials_iridescence: film thickness is authored in nanometers.
    // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_iridescence
    struct IridescenceSettings {
        core::f32 mFactor{};
        core::f32 mIOR{ 1.3f };
        core::f32 mThicknessMinimum{ 100.0f };
        core::f32 mThicknessMaximum{ 400.0f };
        core::i32 mFactorTextureSet{};
        core::i32 mThicknessTextureSet{};
    };

    // KHR_materials_sheen
    // An independent layer: clearcoat remains above sheen, which covers the base.
    // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_sheen
    struct SheenSettings {
        core::float3 mColorFactor{};
        core::f32 mRoughnessFactor{};
        core::i32 mColorTextureSet{};
        core::i32 mRoughnessTextureSet{};
        // Full Charlie visibility is the default; Ashikhmin is the cheaper option.
        bool mUseSimplerVisibilityTerm{};
    };

    /** @brief OpenPBR lobes beyond glTF's, shared by raster and path tracing.
     * https://academysoftwarefoundation.github.io/OpenPBR/
     *
     * - Diffuse roughness: the energy-preserving Oren–Nayar model ( EON, Portsmouth, Kutz and
     *   Hill, JCGT 14(1), 2025 ); zero is Lambert. https://jcgt.org/published/0014/01/06/
     * - Anisotropy: OpenPBR's specular_roughness_anisotropy, stretching the GGX lobe along the
     *   tangent rotated by mAnisotropyRotation turns.
     * - Coat colour, IOR and darkening: the clear coat model's absorbing layer ( OpenPBR coat ).
     *   Darkening starts at zero, glTF's clear coat; OpenPBR imports set its own default of one.
     * - Dispersion: KHR_materials_dispersion's 20 / Abbe number, for dielectrics; only the
     *   spectral path tracer separates wavelengths.
     *   https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_dispersion
     */
    struct LobeSettings {
        core::f32 mDiffuseRoughness{};
        core::f32 mAnisotropy{};
        core::f32 mAnisotropyRotation{};
        core::float3 mCoatColor{ 1.0f };
        core::f32 mCoatIOR{ 1.5f };
        core::f32 mCoatDarkening{};
        core::f32 mDispersion{};

        MKT_NODISCARD auto operator==( const LobeSettings & ) const -> bool = default;
    };

    /** @brief Raster shading controls. Toon uses a soft threshold; cell shading uses discrete bands. */
    struct SurfaceShadingSettings {
        core::f32 mCoatWeight{ 1.0f };
        core::f32 mCoatRoughness{ 0.1f };
        core::f32 mToonThreshold{ 0.5f };
        core::f32 mToonSoftness{ 0.05f };
        core::i32 mCellBands{ 4 };
        core::float3 mContourColor{ 0.015f };
        core::f32 mContourWidth{ 2.0f };// Screen pixels; zero disables the silhouette.
    };


    /** @brief Artist-friendly screen-space diffusion, following bentoBAUX's Unity 6 pipeline.
     * https://bentobaux.github.io/posts/separable-subsurface-scattering-in-unity-6/
     * Sigma in pixels = profile sigma * scatter scale * 2. */
    struct SubsurfaceSettings {
        // PBRT Skin1 coefficients in mm^-1. UnitsPerMillimeter converts to scene units.
        // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp
        core::float3 mAbsorption{ 0.032f, 0.17f, 0.48f };
        core::float3 mScattering{ 0.74f, 0.88f, 1.01f };
        core::f32 mIndexOfRefraction{ 1.3f };
        core::f32 mAnisotropy{};
        core::f32 mUnitsPerMillimeter{ 0.001f };

        core::f32 mScatterScale{ 2.0f };
        core::f32 mStrength{ 1.0f };
        // Per-channel scattering amount; preserves uniform illumination.
        core::float3 mColor{ 1.0f };
        // Scattering opacity, independent of AlphaMode and surface coverage.
        core::f32 mOpacity{ 0.0f };
        core::float3 mNear{ 0.35f, 0.07f, 0.035f };
        core::float3 mFar{ 1.0f, 0.12f, 0.10f };
        core::f32 mNearWeight{ 0.5f };
        // Relative view-depth discontinuity threshold. Zero disables depth rejection.
        core::f32 mDepthRejection{ 0.02f };
        // Optional artist-authored thickness, in the same units as transmission distances.
        core::f32 mThickness{ 1.0f };
        core::f32 mTranslucency{ 0.0f };
        core::i32 mSamples{ 65 };
    };

    /** @brief Normalized RGB weights and integer pixel offsets, center first. */
    struct SubsurfaceKernel {
        eastl::array<core::float4, 65> mSamples{};
    };

    // I need to lead the sampler specifications for these materials
    // some mesh are properly rendered with specific type of sampler properties
    // I had issues rendering Sponza because I was using clamp to edge whereas
    // the wall bricks needed repeat
    struct SamplingProperties {
        float mMipLevels{ 1.0f };

        renderer::rhi::SamplerFilter mMinFilter{ renderer::rhi::SamplerFilter::eNearest };
        renderer::rhi::SamplerFilter mMagFilter{ renderer::rhi::SamplerFilter::eNearest };
        renderer::rhi::SamplerWrapMode mWrapU{ renderer::rhi::SamplerWrapMode::eRepeat };
        renderer::rhi::SamplerWrapMode mWrapV{ renderer::rhi::SamplerWrapMode::eRepeat };
        renderer::rhi::SamplerWrapMode mWrapW{ renderer::rhi::SamplerWrapMode::eRepeat };
    };

    // KHR_texture_transform
    // Per texture, because colour, normal and occlusion maps may share an image
    // or UV set while using different atlas regions/tiling. Rotation is radians.
    // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_transform
    struct TextureTransform {
        core::float2 mOffset{};
        core::float2 mScale{ 1.0f };
        core::f32 mRotation{};
    };

    struct PBRMap {
        renderer::rhi::TextureHandle mTexture{};
        MapType mMapType{ MapType::eInvalid };
        TextureTransform mTransform{};
    };

    struct SurfaceMaterialDescription {
        eastl::string mName{};

        AlphaMode mAlphaMask{ AlphaMode::eOpaque };
        Workflow mWorkflow{ Workflow::eMetallicRoughness };

        // Base color/Albedo
        core::float4 BaseColorFactor{ 1.f, 1.f, 1.f, 1.f };
        core::float4 DiffuseFactor{ 1.f, 1.f, 1.f, 1.f };
        core::float4 SpecularFactor{ 0.f, 0.f, 0.f, 0.f };
        core::float3 EmissiveFactor{ 1.f, 1.f, 1.f };

        core::f32 MetallicFactor{ 1.f };
        core::f32 RoughnessFactor{ 1.f };
        core::f32 GlossinessFactor{ 1.f };
        core::f32 NormalScale{ 1.f };
        core::f32 ClearCoatNormalScale{ 1.f };
        CheckerboardSettings mCheckerboard{};
        FoliageWindSettings mFoliageWind{};
        ShadingModel mShadingModel{};
        SurfaceShadingSettings mSurfaceShading{};
        // KHR_materials_iridescence
        IridescenceSettings mIridescence{};
        // KHR_materials_sheen
        SheenSettings mSheen{};
        // KHR_materials_specular
        SpecularSettings mSpecular{};
        // OpenPBR diffuse roughness, anisotropy, coat and dispersion
        LobeSettings mLobes{};
        DielectricSettings mDielectric{};
        ConductorSettings mConductor{};
        core::f32 OcclusionStrength{ 1.f };
        core::f32 EmissiveStrength{ 1.f };
        core::f32 AlphaMaskCutoff{ 1.0f };

        // Texture UV sets (Maps can either use UV0 or UV1)
        // UV0 assumed by default unless otherwise specified
        core::i32 BaseColorTextureSet{ 0 };
        core::i32 MetallicRoughnessTextureSet{ 0 };
        core::i32 SpecularGlossinessSet{ 0 };
        core::i32 NormalTextureSet{ 0 };
        core::i32 ClearCoatNormalTextureSet{ 0 };
        core::i32 OcclusionTextureSet{ 0 };
        core::i32 EmissiveTextureSet{ 0 };

        // GLTF Extensions
        bool Unlit{ false };
        bool mIsDoubleSided{ false };

        // One image may supply several map roles. Preserve every binding while the
        // asset factory shares the underlying image resource.
        eastl::vector<eastl::pair<filesystem::Path, PBRMap>> mTextureBindings{};
        ColorGradientSettings mColorGradient{};
    };

    // Every decal channel a surface can take: colour, normal, roughness, metallic, occlusion and
    // emission, one bit each in that order ( scene::kDecalChannel* in Scene/Components/DecalComponent.hh ).
    inline constexpr core::u32 kDecalChannelsAll{ ( 1u << 6 ) - 1 };

    class SurfaceMaterial final : public IMaterial, public core::RevisionTracked {
    public:
        auto SetCompressionEnabled( bool enabled ) -> void override;
        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        auto SetColorGradient( const ColorGradientSettings &settings ) -> void;
        MKT_NODISCARD auto GetColorGradient() const -> const ColorGradientSettings &;

        explicit SurfaceMaterial( eastl::string_view name = "PBR" );
        explicit SurfaceMaterial( const SurfaceMaterialDescription &props );

        SurfaceMaterial( const SurfaceMaterial &other );

        auto Deserialize( const filesystem::Path &filename ) -> void override;
        auto Serialize( const filesystem::Path &filename ) const -> void override;

        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        /** The properties and graph as text, for editor undo; RestoreSnapshot applies it in place. */
        MKT_NODISCARD auto CaptureSnapshot() const -> eastl::string;
        auto RestoreSnapshot( eastl::string_view snapshot ) -> void;

        /**
         * @brief What makes two materials interchangeable: every property but the name, the graph and each
         * texture's file.
         * Materials with equal keys can share one material. Empty when this one can't be compared: a
         * texture with no file ( embedded in a model ) could differ while looking the same here.
         */
        MKT_NODISCARD auto GetSharingKey() const -> eastl::string;

        auto SetSpecular( const SpecularSettings &settings ) -> void;
        auto SetIridescence( const IridescenceSettings &settings ) -> void;
        auto SetSheen( const SheenSettings &settings ) -> void;
        auto SetLobes( const LobeSettings &settings ) -> void;
        auto SetCheckerboard( const CheckerboardSettings &settings ) -> void;
        auto SetFoliageWind( const FoliageWindSettings &settings ) -> void;
        auto SetHeightMapping( HeightMappingSettings settings ) -> void;
        auto SetTextureReference( MapType type, const filesystem::Path &path ) -> void;

        auto SetUvTransform( const core::float4 &transform ) -> void;
        auto SetTextureTransform( MapType type, const TextureTransform &transform ) -> void;

        auto RemoveTexture( MapType type ) -> void;

        auto UpdateTextureResidency( bool wanted = true ) -> void;

        auto UseTexture( MapType type, bool use = true ) -> void;
        auto SetTexture( MapType type, const renderer::rhi::TextureHandle &texture ) -> void;
        auto SetTexture( MapType type, const asset::AssetHandle<asset::Texture> &texture ) -> void;

        // ===============================
        // Scalar & Factor Setters
        // ===============================
        auto SetAlphaMask( AlphaMode mode ) -> void;
        auto SetWorkflow( Workflow mode ) -> void;

        auto SetBaseColorFactor( const core::float4 &value ) -> void;
        auto SetDiffuseFactor( const core::float4 &value ) -> void;
        auto SetSpecularFactor( const core::float4 &value ) -> void;
        auto SetEmissiveFactor( const core::float3 &value ) -> void;

        auto SetAoFactor( core::f32 v ) -> void;
        auto SetMetallicFactor( core::f32 v ) -> void;
        auto SetRoughnessFactor( core::f32 v ) -> void;
        auto SetGlossinessFactor( core::f32 v ) -> void;
        auto SetClearCoatNormalScale( core::f32 v ) -> void;
        auto SetClearCoatNormalTextureSet( core::i32 set ) -> void;

        auto SetNormalScale( core::f32 v ) -> void;
        auto SetOcclusionStrength( core::f32 v ) -> void;
        auto SetEmissiveStrength( core::f32 v ) -> void;
        auto SetAlphaMaskCutoff( core::f32 v ) -> void;
        auto SetIsDoubleSided( bool value ) -> void;

        /** The decal channels this material takes ( scene::kDecalChannel* bits, Unreal's Decal Response ):
         * decals change only these on its surfaces, in every renderer. All by default; none refuses decals. */
        auto SetDecalChannels( core::u32 channels ) -> void;

        // ===============================
        // UV Set Setters
        // ===============================
        auto SetBaseColorTextureSet( core::i32 set ) -> void;
        auto SetMetallicRoughnessTextureSet( core::i32 set ) -> void;
        auto SetSpecularGlossinessSet( core::i32 set ) -> void;
        auto SetNormalTextureSet( core::i32 set ) -> void;
        auto SetOcclusionTextureSet( core::i32 set ) -> void;
        auto SetEmissiveTextureSet( core::i32 set ) -> void;

        // ===============================
        // Shading Model
        // ===============================
        auto SetShadingModel( ShadingModel model ) -> void;
        auto SetSurfaceShading( const SurfaceShadingSettings &settings ) -> void;
        auto SetDielectric( const DielectricSettings &settings ) -> void;
        auto SetConductor( const ConductorSettings &settings ) -> void;

        /** @brief Updates diffusion settings and invalidates uploaded material data. */
        auto SetSubsurface( const SubsurfaceSettings &settings ) -> void;

        auto SetName( eastl::string_view newName ) -> void override;

        MKT_NODISCARD auto GetCheckerboard() const -> const CheckerboardSettings &;
        MKT_NODISCARD auto GetFoliageWind() const -> const FoliageWindSettings &;
        MKT_NODISCARD auto GetHeightImage() const -> asset::ImageHandle;
        MKT_NODISCARD auto GetHeightMapping() const -> const HeightMappingSettings &;
        MKT_NODISCARD auto GetTexturePath( MapType type ) const -> filesystem::Path;

        MKT_NODISCARD auto IsOpaque() const -> bool;
        MKT_NODISCARD auto IsTransparent() const -> bool;

        MKT_NODISCARD auto IsTextureUsed( MapType type ) const -> bool;

        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path &;

        MKT_NODISCARD auto GetClearCoatNormalScale() const -> float;
        MKT_NODISCARD auto GetClearCoatNormalTextureSet() const -> core::i32;
        MKT_NODISCARD auto GetUvTransform() const -> const core::float4 &;
        MKT_NODISCARD auto GetTextureTransform( MapType type ) const -> const TextureTransform &;
        MKT_NODISCARD auto GetTextureTransformRows( MapType type ) const -> eastl::array<core::float4, 2>;

        // ===============================
        // Bloom
        // ===============================
        auto EnableBloom( bool enable ) -> void;

        // ===============================
        // Scalar & Factor Getters
        // ===============================
        MKT_NODISCARD auto GetAlphaMask() const -> AlphaMode;
        MKT_NODISCARD auto GetWorkflow() const -> Workflow;

        MKT_NODISCARD auto GetBaseColorFactor() const -> const core::float4 &;
        MKT_NODISCARD auto GetDiffuseFactor() const -> const core::float4 &;
        MKT_NODISCARD auto GetSpecularFactor() const -> const core::float4 &;
        MKT_NODISCARD auto GetEmissiveFactor() const -> const core::float3 &;

        MKT_NODISCARD auto GetAoFactor() const -> float;
        MKT_NODISCARD auto GetMetallicFactor() const -> float;
        MKT_NODISCARD auto GetRoughnessFactor() const -> float;
        MKT_NODISCARD auto GetGlossinessFactor() const -> float;
        MKT_NODISCARD auto GetNormalScale() const -> float;
        MKT_NODISCARD auto GetOcclusionStrength() const -> float;
        MKT_NODISCARD auto GetEmissiveStrength() const -> float;
        MKT_NODISCARD auto GetAlphaMaskCutoff() const -> float;

        // ===============================
        // UV Set Getters
        // ===============================
        MKT_NODISCARD auto GetBaseColorTextureSet() const -> core::i32;
        MKT_NODISCARD auto GetMetallicRoughnessTextureSet() const -> core::i32;
        MKT_NODISCARD auto GetSpecularGlossinessSet() const -> core::i32;
        MKT_NODISCARD auto GetNormalTextureSet() const -> core::i32;
        MKT_NODISCARD auto GetOcclusionTextureSet() const -> core::i32;
        MKT_NODISCARD auto GetEmissiveTextureSet() const -> core::i32;

        MKT_NODISCARD auto IsDoubleSided() const -> bool;
        MKT_NODISCARD auto GetDecalChannels() const -> core::u32;
        MKT_NODISCARD auto IsBloomy() const -> bool;

        MKT_NODISCARD auto HasTexture( MapType type ) const -> bool;
        MKT_NODISCARD auto GetTexture( MapType type ) const -> renderer::rhi::TextureHandle;

        MKT_NODISCARD auto GetShadingModel() const -> ShadingModel;
        MKT_NODISCARD auto GetSpecular() const -> const SpecularSettings &;
        MKT_NODISCARD auto GetIridescence() const -> const IridescenceSettings &;
        MKT_NODISCARD auto GetSheen() const -> const SheenSettings &;
        MKT_NODISCARD auto GetLobes() const -> const LobeSettings &;
        MKT_NODISCARD auto GetSurfaceShading() const -> const SurfaceShadingSettings &;
        MKT_NODISCARD auto GetDielectric() const -> const DielectricSettings &;
        MKT_NODISCARD auto GetConductor() const -> const ConductorSettings &;
        MKT_NODISCARD auto GetConductorReflectance() const -> core::float3;

        /** Presets initialize the same editable optical properties; they are not shading models. */
        auto ApplyConductorPreset( core::u32 preset ) -> void;
        auto ApplyDielectricPreset( core::u32 preset ) -> void;
        auto ApplySubsurfacePreset( core::u32 preset ) -> void;
        MKT_NODISCARD auto GetSubsurface() const -> const SubsurfaceSettings &;

        auto ApplyGraph() -> void override;
        MKT_NODISCARD auto GetGraph() -> graph::MaterialGraphState * override;
        MKT_NODISCARD auto GetGraph() const -> const graph::MaterialGraphState * override;
        MKT_NODISCARD auto GetName() const -> const eastl::string & override;

        ~SurfaceMaterial() override = default;

    private:

        // YAML is an implementation detail of the ISerializable entry points.
        MKT_NODISCARD auto SerializeProperties( bool includeGraph = true ) const -> YAML::Node;
        auto RestoreProperties( const YAML::Node &node ) -> void;

        mutable filesystem::Path mSourcePath{};

        eastl::string mName{};
        ColorGradientSettings mColorGradient{};
        graph::MaterialGraphState mGraph{ graph::MaterialDomain::eSurface };
        ShadingModel mShadingModel{};
        SubsurfaceSettings mSubsurface{};
        SurfaceShadingSettings mSurfaceShading{};
        // KHR_materials_iridescence
        IridescenceSettings mIridescence{};
        // KHR_materials_sheen
        SheenSettings mSheen{};
        // KHR_materials_specular
        SpecularSettings mSpecular{};
        LobeSettings mLobes{};
        DielectricSettings mDielectric{};
        ConductorSettings mConductor{};

        AlphaMode mAlphaMask{ AlphaMode::eOpaque };
        Workflow mWorkflow{ Workflow::eMetallicRoughness };

        // Base color/Albedo
        core::float4 mBaseColorFactor{ 1.f, 1.f, 1.f, 1.f };
        core::float4 mDiffuseFactor{ 1.f, 1.f, 1.f, 1.f };
        core::float4 mSpecularFactor{ 0.f, 0.f, 0.f, 0.f };
        core::float3 mEmissiveFactor{ 0.f, 0.f, 0.f };

        // Scalars
        core::f32 mAoFactor{ 1.f };
        core::f32 mMetallicFactor{ 1.f };
        core::f32 mRoughnessFactor{ 1.f };
        core::f32 mGlossinessFactor{ 1.f };
        CheckerboardSettings mCheckerboard{};
        FoliageWindSettings mFoliageWind{};
        HeightMappingSettings mHeightMapping{};
        mutable std::mutex mHeightImageMutex{};
        mutable filesystem::Path mHeightImagePath{};
        mutable asset::ImageHandle mHeightImage{};
        core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        eastl::array<TextureTransform, static_cast<core::usize>( MapType::eCount )> mTextureTransforms{};
        core::f32 mNormalScale{ 1.f };
        core::f32 mClearCoatNormalScale{ 1.f };
        core::i32 mClearCoatNormalTextureSet{};
        core::f32 mOcclusionStrength{ 1.f };
        core::f32 mEmissiveStrength{ 0.f };
        core::f32 mAlphaMaskCutoff{ 1.0f };

        // UV sets
        core::i32 mBaseColorTextureSet{};
        core::i32 mMetallicRoughnessTextureSet{};
        core::i32 mSpecularGlossinessTextureSet{};
        core::i32 mNormalTextureSet{};
        core::i32 mOcclusionTextureSet{};
        core::i32 mEmissiveTextureSet{};

        bool mIsBloomy{ false };
        bool mIsDoubleSided{ false };
        core::u32 mDecalChannels{ kDecalChannelsAll };

        // Note: Materials reference both textures and samplers.
        // Textures provide the image data, while samplers define how that data is read
        // (filtering, addressing, LOD behavior, etc.).
        // This separation allows the same texture to be reused across materials
        // with different sampling settings.
        struct StreamedTexture {
            asset::AssetRef<asset::Texture> mReference{};
            asset::AssetHandle<asset::Texture> mRequest{};
        };
        eastl::unordered_map<MapType, StreamedTexture> mStreamedTextures{};
        std::chrono::steady_clock::time_point mLastTextureUse{ std::chrono::steady_clock::now() };
        ankerl::unordered_dense::map<MapType, renderer::rhi::TextureHandle> mTextures{};
        eastl::array<bool, static_cast<core::usize>( MapType::eCount )> mUseTextures{};
        ankerl::unordered_dense::map<MapType, renderer::rhi::SamplerHandle> mSamplers{};
    };

    using SurfaceMaterialHandle = core::Ref<SurfaceMaterial>;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_SURFACE_MATERIAL_HH
