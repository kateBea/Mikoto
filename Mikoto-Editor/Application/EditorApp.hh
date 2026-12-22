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

#ifndef MIKOTO_APPLICATION_EDITOR_APP_HH
#define MIKOTO_APPLICATION_EDITOR_APP_HH

#include <EASTL/functional.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Engine/Engine.hh>
#include <Engine/Application.hh>

#include <Platform/Window.hh>
#include <Platform/EventSystem.hh>

#include <Theme/ThemeManager.hh>

namespace mikoto::editor {

    /** Startup progress for the splash window: a fraction from 0 to 1 and the current step. */
    using StartupProgressTask = eastl::function<void( core::f32, eastl::string_view )>;

    // The splash's progress bar: the engine's services fill the first part, then the editor.
    inline constexpr core::f32 kStartupEngineShare{ 0.8f };
    inline constexpr core::f32 kStartupThemeProgress{ 0.85f };
    inline constexpr core::f32 kStartupEditorProgress{ 0.9f };

    class EditorApp final : public engine::Application, public platform::Subscriber {
    public:
        explicit EditorApp( platform::IWindow* window, core::u32 textureCompressionWorkerCount = 0 );

        auto Run() -> void override;
        auto Init() -> void override;
        auto Update() -> void override;
        auto Shutdown() -> void override;

        /** Receives Init's progress; set before Init. */
        auto SetStartupProgress( StartupProgressTask progress ) -> void;

    private:
        // [Internal constants]
        static constexpr core::u32 kUpdateInterval{ 1000 }; // 1s

    private:
        // [Internal usage]
        auto InitEventCallbacks() -> void;
        auto UpdateWindowTitleBar() -> void;

        auto ShutdownEditorResources() -> void;

    private:
        platform::IWindow* mWindow{};
        core::u32 mTextureCompressionWorkerCount{};

        eastl::string mOriginalTitle{};
        eastl::unique_ptr<engine::Engine> mEngine{};
        eastl::unique_ptr<ThemeManager> mThemeManager{};
        StartupProgressTask mStartupProgressTask{};

        // Time in ms since last time
        // frame-time was updated
        core::f64 mLastUpdateTime{ 0 };
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_EDITOR_APP_HH

