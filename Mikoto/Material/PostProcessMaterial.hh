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

#ifndef MIKOTO_MATERIAL_POST_PROCESS_MATERIAL_HH
#define MIKOTO_MATERIAL_POST_PROCESS_MATERIAL_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Material/ColorGradient.hh>
#include <Material/Material.hh>
#include <Material/Graph/MaterialGraphState.hh>
#include <Material/PostProcessSettings.hh>
#include <Material/ScreenEffect.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Postprocess/Bloom.hh>
#include <Renderer/Postprocess/ChromaticAberration.hh>

namespace mikoto::material {

    /** How a post-process material starts. */
    struct PostProcessMaterialDescription {
        eastl::string_view mName{};
    };

    /** When the material runs: on light, or on finished colors. */
    enum class PostProcessStage : core::u8 {
        eBeforeToneMapping,
        eAfterToneMapping
    };

    /** What the material does to the picture. */
    enum class PostProcessMaterialCategory : core::u8 {
        eBuiltIn, /**< the engine's adjustments alone */
        eCustom   /**< a screen effect of the project after them ( ScreenEffectSettings ) */
    };

    /**
     * This will be used for effects applied on top of an image
     * a good example is the chromatic aberration effect,
     * takes as input the final HDR shading image
     * the idea is that an effect like this is achieved only by tweaking
     * parameters from this material and apply those properties on the target image
     * See the PostProcessModule in the frame graph
     */
    class PostProcessMaterial final : public IMaterial {
    public:
        explicit PostProcessMaterial( eastl::string_view name = "PostProcessMaterial" );
        explicit PostProcessMaterial( const PostProcessMaterialDescription& desc );

        PostProcessMaterial( const PostProcessMaterial& other );

        auto SetCompressionEnabled( bool enabled ) -> void override;

        auto SetColorGradient( const ColorGradientSettings &settings ) -> void;

        auto Deserialize( const filesystem::Path &filename ) -> void override;
        auto Serialize( const filesystem::Path &filename ) const -> void override;

        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        auto SetContrast( core::f32 value ) -> void;
        auto SetSaturation( core::f32 value ) -> void;
        auto SetTintColor( const core::float4& value ) -> void;

        auto SetColorCorrectionSettings( const ColorCorrectionSettings &settings ) -> void;

        auto SetColorGradingSettings( const ColorGradingSettings &settings ) -> void;

        auto SetFilmGrainSettings( const FilmGrainSettings &settings ) -> void;

        auto SetLensDistortionSettings( const LensDistortionSettings &settings ) -> void;

        auto SetStage( PostProcessStage stage ) -> void;
        auto SetFilmGrainEnabled( bool enabled ) -> void;
        auto SetBloomSettings( renderer::BloomSettings settings ) -> void;
        auto SetChromaticAberrationSettings( renderer::ChromaticAberrationSettings settings ) -> void;

        auto SetName( eastl::string_view newName ) -> void override;
        auto SetCategory( PostProcessMaterialCategory category ) -> void;

        /** The project's own effect; it runs when the category is custom. */
        auto SetScreenEffect( const ScreenEffectSettings &settings ) -> void;

        auto ApplyGraph() -> void override;

        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        MKT_NODISCARD auto GetColorGradient() const -> const ColorGradientSettings &;

        MKT_NODISCARD auto GetColorCorrectionSettings() const -> const ColorCorrectionSettings &;

        MKT_NODISCARD auto GetColorGradingSettings() const -> const ColorGradingSettings &;

        MKT_NODISCARD auto GetFilmGrainSettings() const -> const FilmGrainSettings &;

        MKT_NODISCARD auto GetLensDistortionSettings() const -> const LensDistortionSettings &;

        MKT_NODISCARD auto GetName() const -> const eastl::string& override;

        MKT_NODISCARD auto IsBloomEnabled() const -> bool;
        MKT_NODISCARD auto IsFilmGrainEnabled() const -> bool;
        MKT_NODISCARD auto GetStage() const -> PostProcessStage;
        MKT_NODISCARD auto IsChromaticAberrationEnabled() const -> bool;
        MKT_NODISCARD auto GetBloomSettings() const -> const renderer::BloomSettings&;
        MKT_NODISCARD auto GetChromaticAberrationSettings() const -> const renderer::ChromaticAberrationSettings&;

        MKT_NODISCARD auto GetCategory() const -> PostProcessMaterialCategory;
        MKT_NODISCARD auto GetScreenEffect() const -> const ScreenEffectSettings &;

        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path&;

        MKT_NODISCARD auto GetContrast() const -> core::f32;
        MKT_NODISCARD auto GetSaturation() const -> core::f32;
        MKT_NODISCARD auto GetTintColor() const -> const core::float4&;
        MKT_NODISCARD auto Evaluate( const core::float3& color ) const -> core::float3;

        MKT_NODISCARD auto GetGraph() -> graph::MaterialGraphState * override;
        MKT_NODISCARD auto GetGraph() const -> const graph::MaterialGraphState * override;

        ~PostProcessMaterial() override;

    private:
        // [Internal usage]
        auto RestoreProperties( const yaml::Node& node ) -> void;

        MKT_NODISCARD auto SerializeProperties( bool includeGraph = true ) const -> yaml::Node;

    private:
        eastl::string mName{};
        ColorGradientSettings mColorGradient{ .mOptions = core::uint4{ 0u, 8u, 2u, 0u } };
        core::f32 mContrast{ 1.0f };
        core::f32 mSaturation{ 1.0f };
        core::float4 mTintColor{ 1.0f };

        // Colour.
        ColorCorrectionSettings mColorCorrection{};
        ColorGradingSettings mColorGrading{};

        // Film and lens.
        FilmGrainSettings mFilmGrain{};
        LensDistortionSettings mLensDistortion{};
        bool mFilmGrainEnabled{};

        renderer::BloomSettings mBloom{ renderer::BloomLook{}, false };
        renderer::ChromaticAberrationSettings mChromaticAberration{};

        PostProcessStage mStage{ PostProcessStage::eBeforeToneMapping };
        PostProcessMaterialCategory mCategory{ PostProcessMaterialCategory::eBuiltIn };
        ScreenEffectSettings mScreenEffect{};

        graph::MaterialGraphState mGraph{ graph::MaterialDomain::ePostProcess };

        mutable filesystem::Path mSourcePath{};
    };

}// namespace Mikoto

#endif// MIKOTO_MATERIAL_POST_PROCESS_MATERIAL_HH
