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


#include <Application/EditorState.hh>
#include <Application/RendererTools.hh>

#include <FrameGraph/GpuProfiler.hh>

#include <Graphics/Core/RenderContext.hh>
#include <Graphics/Core/RenderSystem.hh>

namespace mikoto::editor {

    static constexpr eastl::string_view kAlbedoLayer{ "albedo" };
    static constexpr eastl::string_view kSpecularAlbedoLayer{ "specular_albedo" };
    static constexpr eastl::string_view kNormalLayer{ "normal" };
    static constexpr core::cstr kDepthChannel{ "Z" };
    static constexpr core::cstr kCoverageChannel{ "A" };

    auto GetMeasuredRenderer( const EditorState &state ) -> const graphics::ISceneRenderer * {
        const graphics::ISceneRenderer *preferred{ state.mRuntimeActive ? state.mGameRenderer : state.mEditorRenderer };
        const graphics::ISceneRenderer *other{ state.mRuntimeActive ? state.mEditorRenderer : state.mGameRenderer };

        if ( !preferred || !other ) {
            return preferred ? preferred : other;
        }

        const auto &profiler{ graphics::RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        const auto isDrawn{ [&profiler]( const graphics::ISceneRenderer &renderer ) {
            return profiler.GetViewMilliseconds( GetGraphInspection( renderer ).GetGpuView() ) > 0.0;
        } };

        return !isDrawn( *preferred ) && isDrawn( *other ) ? other : preferred;
    }

    auto AddReferenceAovLayers( asset::ExrImage &exr, const graphics::ReferenceImage &image ) -> void {
        if ( image.mAlbedo.empty() ) {
            return;
        }

        exr.AddRgb( kAlbedoLayer, image.mAlbedo.data(), graphics::kReferenceChannels );
        exr.AddRgb( kSpecularAlbedoLayer, image.mSpecularAlbedo.data(), graphics::kReferenceChannels );
        exr.AddRgb( kNormalLayer, image.mNormal.data(), graphics::kReferenceChannels );
        exr.mChannels.push_back( asset::ExrChannel{ .mName = kDepthChannel, .mSamples = { image.mDepth.begin(), image.mDepth.end() } } );
        exr.mChannels.push_back( asset::ExrChannel{ .mName = kCoverageChannel, .mSamples = { image.mCoverage.begin(), image.mCoverage.end() } } );
    }

    class NullPicking final : public graphics::IScenePicking {
    public:
        auto CancelPick() -> void override {}
        auto GetPickResult() -> eastl::optional<core::u32> override { return eastl::nullopt; }
        auto RequestPick( const graphics::ReadPixelViewportInfo &, eastl::span<const core::u64> ) -> bool override { return false; }

        auto ReadSelectionRectangle( const graphics::ReadPixelViewportInfo &, const graphics::ReadPixelViewportInfo & ) const
            -> eastl::vector<core::u32> override {
            return {};
        }
    };

    class NullGraphInspection final : public graphics::IGraphInspection {
    public:
        auto GetGpuView() const -> core::u32 override { return graphics::GpuView::kNone; }
    };

    auto GetPreviewQuality() -> graphics::QualityDescription {
        return graphics::QualityDescription{}
            .SetResolution( rhi::RenderResolution::e720P )
            .SetAntiAliasing( graphics::AntiAliasing::eNone )
            .SetAmbientOcclusion( graphics::AmbientOcclusionMethod::eNone );
    }

    auto SetHoverHighlight( graphics::ISceneRenderer &renderer, const core::u32 id ) -> void {
        EditRendererSettings( renderer, [id]( graphics::SceneRenderSettings &settings ) {
            settings.mView.mHoverHighlight = id;
        } );
    }

    auto SelectFinalImage( graphics::ISceneRenderer &renderer, const graphics::FinalImageType type ) -> void {
        EditRendererSettings( renderer, [type]( graphics::SceneRenderSettings &settings ) {
            settings.mView.mFinalImage = type;
        } );
    }

    auto GetPicking( graphics::ISceneRenderer &renderer ) -> graphics::IScenePicking & {
        static NullPicking none{};
        auto *picking{ renderer.GetPicking() };
        return picking ? *picking : none;
    }

    auto ReadStatistics( const graphics::ISceneRenderer &renderer ) -> graphics::ViewStatistics {
        const auto *diagnostics{ renderer.GetDiagnostics() };
        return diagnostics ? diagnostics->Read() : graphics::ViewStatistics{};
    }

    auto GetGraphInspection( const graphics::ISceneRenderer &renderer ) -> const graphics::IGraphInspection & {
        static const NullGraphInspection none{};
        const auto *inspection{ renderer.GetGraphInspection() };
        return inspection ? *inspection : none;
    }
}// namespace mikoto::editor
