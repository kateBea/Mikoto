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

#include <Renderer/Core/GpuProfiler.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::editor {

    static constexpr eastl::string_view kAlbedoLayer{ "albedo" };
    static constexpr eastl::string_view kSpecularAlbedoLayer{ "specular_albedo" };
    static constexpr eastl::string_view kNormalLayer{ "normal" };
    static constexpr core::cstr kDepthChannel{ "Z" };
    static constexpr core::cstr kCoverageChannel{ "A" };

    auto GetMeasuredRenderer( const EditorState &state ) -> const renderer::ISceneRenderer * {
        const renderer::ISceneRenderer *preferred{ state.mRuntimeActive ? state.mGameRenderer : state.mEditorRenderer };
        const renderer::ISceneRenderer *other{ state.mRuntimeActive ? state.mEditorRenderer : state.mGameRenderer };

        if ( !preferred || !other ) {
            return preferred ? preferred : other;
        }

        const auto &profiler{ renderer::RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        const auto isDrawn{ [&profiler]( const renderer::ISceneRenderer &renderer ) {
            return profiler.GetViewMilliseconds( GetGraphInspection( renderer ).GetGpuView() ) > 0.0;
        } };

        return !isDrawn( *preferred ) && isDrawn( *other ) ? other : preferred;
    }

    auto AddReferenceAovLayers( asset::ExrImage &exr, const renderer::ReferenceImage &image ) -> void {
        if ( image.mAlbedo.empty() ) {
            return;
        }

        exr.AddRgb( kAlbedoLayer, image.mAlbedo.data(), renderer::kReferenceChannels );
        exr.AddRgb( kSpecularAlbedoLayer, image.mSpecularAlbedo.data(), renderer::kReferenceChannels );
        exr.AddRgb( kNormalLayer, image.mNormal.data(), renderer::kReferenceChannels );
        exr.mChannels.push_back( asset::ExrChannel{ .mName = kDepthChannel, .mSamples = { image.mDepth.begin(), image.mDepth.end() } } );
        exr.mChannels.push_back( asset::ExrChannel{ .mName = kCoverageChannel, .mSamples = { image.mCoverage.begin(), image.mCoverage.end() } } );
    }

    class NullPicking final : public renderer::IScenePicking {
    public:
        auto CancelPick() -> void override {}
        auto GetPickResult() -> eastl::optional<core::u32> override { return eastl::nullopt; }
        auto RequestPick( const renderer::ReadPixelViewportInfo &, eastl::span<const core::u64> ) -> bool override { return false; }

        auto ReadSelectionRectangle( const renderer::ReadPixelViewportInfo &, const renderer::ReadPixelViewportInfo & ) const
            -> eastl::vector<core::u32> override {
            return {};
        }
    };

    class NullDiagnostics final : public renderer::ISceneDiagnostics {
    public:
        auto IsDenoiserActive() const -> bool override { return false; }
        auto GetPathSampleCount() const -> core::u32 override { return {}; }
        auto GetTraceDimensions() const -> core::uint2 override { return {}; }
        auto GetSharedMaterialCount() const -> core::usize override { return {}; }
        auto GetPhysicsDebugLineCount() const -> core::u32 override { return {}; }
        auto GetDroppedPhysicsDebugLineCount() const -> core::usize override { return {}; }
        auto GetStatistics() const -> renderer::FrameGraphStatistics override { return {}; }
        auto GetRayTracingError() const -> const eastl::string & override { return mError; }
        auto GetRenderStateError() const -> const eastl::string & override { return mError; }
        auto GetShadowDiagnostics() const -> const renderer::ShadowDiagnostics & override { return mShadows; }
        auto GetPathShaderState() const -> renderer::PathShaderState override { return renderer::PathShaderState::eUniversal; }

    private:
        renderer::ShadowDiagnostics mShadows{};
        eastl::string mError{};
    };

    class NullGraphInspection final : public renderer::IGraphInspection {
    public:
        auto GetNodeControl() const -> const renderer::FGNodeControl & override { return mNodes; }

        auto GetPassStatistics() const -> const ankerl::unordered_dense::map<eastl::string, renderer::FGNodeStatistics> & override {
            return mStatistics;
        }

        auto GetGpuView() const -> core::u32 override { return renderer::GpuView::kNone; }

    private:
        renderer::FGNodeControl mNodes{};
        ankerl::unordered_dense::map<eastl::string, renderer::FGNodeStatistics> mStatistics{};
    };

    auto GetPreviewQuality() -> renderer::QualityDescription {
        return renderer::QualityDescription{}
            .SetResolution( renderer::rhi::RenderResolution::e720P )
            .SetAntiAliasing( renderer::AntiAliasing::eNone )
            .SetAmbientOcclusion( renderer::AmbientOcclusionMethod::eNone );
    }

    auto SetHoverHighlight( renderer::ISceneRenderer &renderer, const core::u32 id ) -> void {
        EditRendererSettings( renderer, [id]( renderer::SceneRenderSettings &settings ) {
            settings.mView.mHoverHighlight = id;
        } );
    }

    auto SelectFinalImage( renderer::ISceneRenderer &renderer, const renderer::FinalImageType type ) -> void {
        EditRendererSettings( renderer, [type]( renderer::SceneRenderSettings &settings ) {
            settings.mView.mFinalImage = type;
        } );
    }

    auto GetPicking( renderer::ISceneRenderer &renderer ) -> renderer::IScenePicking & {
        static NullPicking none{};
        auto *picking{ renderer.GetPicking() };
        return picking ? *picking : none;
    }

    auto GetDiagnostics( const renderer::ISceneRenderer &renderer ) -> const renderer::ISceneDiagnostics & {
        static const NullDiagnostics none{};
        const auto *diagnostics{ renderer.GetDiagnostics() };
        return diagnostics ? *diagnostics : none;
    }

    auto GetGraphInspection( const renderer::ISceneRenderer &renderer ) -> const renderer::IGraphInspection & {
        static const NullGraphInspection none{};
        const auto *inspection{ renderer.GetGraphInspection() };
        return inspection ? *inspection : none;
    }
}// namespace mikoto::editor
