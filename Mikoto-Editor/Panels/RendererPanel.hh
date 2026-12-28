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


#ifndef MIKOTO_PANELS_RENDERER_PANEL_HH
#define MIKOTO_PANELS_RENDERER_PANEL_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/RendererTopics.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Renderer panel is made with. */
    struct RendererPanelCreateInfo {
        EditorState *mState{};
        eastl::function<void()> mOpenGpuProfiler{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** How the scene is drawn: one topic at a time ( RendererTopics.hh ), or what a search finds in all of them. */
    class RendererPanel final : public Panel {
    public:
        explicit RendererPanel( const RendererPanelCreateInfo &createInfo );

        auto OnRender( float timeStep ) -> void override;

        ~RendererPanel() override = default;

    private:
        // [Internal usage]
        auto DrawProblems() const -> void;
        MKT_NODISCARD auto DrawHeader( const RendererTopicContext &context ) -> bool;
        MKT_NODISCARD auto DrawToolbar( const RendererTopicContext &context ) -> bool;
        MKT_NODISCARD auto DrawTopics( RendererTopicContext &context ) -> bool;
        MKT_NODISCARD auto DrawSettings( RendererTopicContext &context ) -> bool;

        MKT_NODISCARD auto IsWide() const -> bool;
        auto DrawTopicList( const RendererTopicContext &context ) -> void;
        auto DrawTopicChoice( const RendererTopicContext &context ) -> void;

        MKT_NODISCARD auto CanMeasure( const RendererTopic &topic ) const -> bool;
        auto MeasureCosts() -> void;
        auto DrawCost( const RendererTopic &topic ) -> void;

        MKT_NODISCARD auto GetTopic( RendererMode mode ) const -> const RendererTopic &;

    private:
        EditorState *mEditorState{};
        eastl::function<void()> mOpenGpuProfiler{};

        // One undo step per finished edit of the project's editor settings.
        UndoGestureTracker<eastl::string> mUndoGesture{};

        // The topic last opened in each mode, by its place in GetRendererTopics.
        eastl::array<core::usize, static_cast<core::usize>( RendererMode::eCount )> mTopics{};
        ImGuiTextFilter mSearch{};
        bool mCrashTestsUnlocked{};

        // Milliseconds on the graphics card, by topic.
        eastl::vector<core::f64> mCosts{};
        core::f64 mCostTime{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_RENDERER_PANEL_HH
