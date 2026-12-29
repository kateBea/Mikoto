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


#ifndef MIKOTO_EDITOR_APPLICATION_RENDERER_TOPICS_HH
#define MIKOTO_EDITOR_APPLICATION_RENDERER_TOPICS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/SettingsForm.hh>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {
    struct EditorState;

    /** The ways to draw a scene that have settings of their own. */
    enum class RendererMode : core::u8 {
        eRaster,
        ePathTraced,
        eCompatibility, /**< the simple renderer of older graphics APIs */
        eCount,
    };

    /** Where a topic stands in the list. */
    enum class RendererTopicGroup : core::u8 {
        eBasics,
        eLight,
        eEffects,
        eEditor,
        eCount,
    };

    /** What the topics of the Renderer panel show and change. */
    struct RendererTopicContext {
        EditorState &mState;
        renderer::ISceneRenderer &mRenderer;

        /** Edited by the topics; the panel applies them at the end. */
        renderer::SceneRenderSettings &mSettings;

        /** What the arrows bring back. */
        const renderer::SceneRenderSettings &mStandard;

        RendererMode mMode{};
        bool mHasRayPipelines{}; /**< path tracing */
        bool mHasRays{};         /**< rays for single effects of the raster picture */
        bool &mCrashTestsUnlocked;

        /** The help of something that needs mHasRays, or why there are none. */
        MKT_NODISCARD auto GetRayHelp( core::cstr helpKey ) const -> core::cstr;
    };

    /** A page of the Renderer panel. Names are localization keys. */
    struct RendererTopic {
        core::cstr mName{};
        core::cstr mAbout{};
        RendererTopicGroup mGroup{};
        eastl::span<const RendererMode> mModes{};

        void ( *mDraw )( SettingsForm &form, RendererTopicContext &context ){};

        /** A word for the list on what is chosen; none if there is nothing to say. */
        eastl::string ( *mGetState )( const RendererTopicContext &context ){};

        /** The steps of the frame that it costs, as the GPU profiler names them. The passes of denoisers count as "Denoising". */
        eastl::span<const core::cstr> mGpuGroups{};

        MKT_NODISCARD auto IsIn( RendererMode mode ) const -> bool;
    };

    /**
     * What the pages work on.
     * @param settings A copy of the renderer's, for the pages to edit; ApplyRendererSettings puts it to work.
     * @param crashTestsUnlocked Remembered by the panel.
     */
    MKT_NODISCARD auto MakeRendererTopicContext( EditorState &state, renderer::SceneRenderSettings &settings, bool &crashTestsUnlocked ) -> RendererTopicContext;

    auto ApplyRendererSettings( EditorState &state, const renderer::SceneRenderSettings &settings ) -> void;

    /** All pages, in the order of the list. */
    MKT_NODISCARD auto GetRendererTopics() -> eastl::span<const RendererTopic>;

    // The pages, by file.

    auto DrawPictureTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawGeometryTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    MKT_NODISCARD auto GetGeometryState( const RendererTopicContext &context ) -> eastl::string;

    auto DrawShadowTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawBouncedLightTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawReflectionTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawOcclusionTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawTransparencyTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    MKT_NODISCARD auto GetShadowState( const RendererTopicContext &context ) -> eastl::string;
    MKT_NODISCARD auto GetBouncedLightState( const RendererTopicContext &context ) -> eastl::string;
    MKT_NODISCARD auto GetReflectionState( const RendererTopicContext &context ) -> eastl::string;
    MKT_NODISCARD auto GetOcclusionState( const RendererTopicContext &context ) -> eastl::string;

    auto DrawDenoisingTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    MKT_NODISCARD auto GetDenoisingState( const RendererTopicContext &context ) -> eastl::string;

    auto DrawPathTracingTopic( SettingsForm &form, RendererTopicContext &context ) -> void;

    auto DrawAirTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawCameraTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawDisplayTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    MKT_NODISCARD auto GetDisplayState( const RendererTopicContext &context ) -> eastl::string;

    auto DrawViewportTopic( SettingsForm &form, RendererTopicContext &context ) -> void;
    auto DrawEngineTopic( SettingsForm &form, RendererTopicContext &context ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RENDERER_TOPICS_HH
