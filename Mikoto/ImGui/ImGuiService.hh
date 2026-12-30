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

#ifndef MIKOTO_IMGUI_IMGUI_SERVICE_HH
#define MIKOTO_IMGUI_IMGUI_SERVICE_HH

#include <imgui.h>

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/optional.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Profiler.hh>
#include <Core/Singleton.hh>

#include <Filesystem/Path.hh>

#include <Platform/Window.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <ImGui/ImGuiRenderer.hh>
#include <ImGui/Utility.hh>

namespace mikoto::imgui {

    /** Settings of the interface service. */
    struct ImGuiServiceDescription {
        platform::IWindow* mWindow{ nullptr };

        /** Holds the interface's fonts: Fira_Sans, Noto_Sans_JP and Icons. */
        filesystem::Path mFontDirectory{};

        /** Where ImGui keeps the windows' places between runs. */
        filesystem::Path mLayoutFile{};
    };

    /**
     * Owns Dear ImGui: input, fonts, layouts, and drawing the interface over the frame.
     *
     * Runs on the render system's device, which starts first. The application prepares and ends its
     * frame inside the render system's:
     *
     * @code
     * renderer::RenderSystem::Get()->PrepareFrame();
     * imgui::ImGuiService::Get()->PrepareFrame();
     *
     * // Update, and draw the panels.
     *
     * imgui::ImGuiService::Get()->EndFrame();
     * renderer::RenderSystem::Get()->SubmitFrame();
     * @endcode
     */
    class ImGuiService final : public core::ServiceBase, public core::Singleton<ImGuiService> {
    public:
        explicit ImGuiService(const ImGuiServiceDescription& options);

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto PrepareFrame() -> void;
        auto EndFrame() const -> void;

        /** Where every window is, docked or floating, as text for QueueLayoutRestore. What tables remember isn't part of it. */
        MKT_NODISCARD static auto CaptureLayout() -> eastl::string;

        /**
         * Queues saved window places for the next frame.
         * @param settings From CaptureLayout; applied before any windows begin rendering.
         */
        auto QueueLayoutRestore( eastl::string settings ) -> void;

        /**
         * Changes the interface font at the next frame boundary.
         * @param path Local font file, or an empty path to restore the default.
         * @param faceIndex Index of the face within a font collection.
         */
        auto QueueInterfaceFont( const filesystem::Path& path, core::u32 faceIndex = 0 ) -> void;

        /** Console owns a separate atlas face, even when it follows the interface family. */
        auto QueueConsoleFont( const filesystem::Path &path, core::u32 faceIndex = 0 ) -> void;
        auto SetConsoleFontScale( core::f32 scale ) -> void;

        /** Lets a widget draw with the frame graph's context, in order with ImGui's own shapes. */
        auto AddDrawTask( ImDrawList& list, DrawTask task ) -> void;

        MKT_NODISCARD auto PushFont( eastl::string_view str ) -> ImGuiScopedTextFont;
        MKT_NODISCARD auto GetFinalComposition() const -> renderer::rhi::TextureHandle;

        MKT_NODISCARD auto PushCodeFont( core::f32 scale = 1.0f ) -> ImGuiScopedTextFont;
        MKT_NODISCARD auto GetGpuMilliseconds() const -> core::f64;
        MKT_NODISCARD auto PushConsoleFont() -> ImGuiScopedTextFont;

        /** The interface font in a heavier weight; null when its family has none that is known. */
        MKT_NODISCARD auto GetStrongFont() const -> ImFont*;
        MKT_NODISCARD auto GetTextureID( const renderer::rhi::TextureHandle& texture, const ImageOptions& options = {} ) -> ImTextureID;

        ~ImGuiService() override = default;

    private:
        // [Internal types]
        struct InterfaceFontRequest {
            filesystem::Path mPath{};
            core::u32 mFaceIndex{};
        };

        static constexpr float kFontBaseSize{ 17.0f };

    private:
        // [Internal usage]
        auto ApplyConsoleFont() -> void;
        auto InitializePlatform() -> void;
        auto ApplyInterfaceFont() -> void;
        auto ApplyStrongFont( const filesystem::Path& path ) -> void;

        /** Gives every font the characters that only a font of the system has, if the language needs them. */
        auto AddLanguageFont() -> void;

        auto AddFont( const filesystem::Path& path ) -> void;
        /** @param excluded Characters to leave to the fonts after it: pairs of the first and last one, then a zero. */
        auto AddIconFont( const filesystem::Path& path, ImFont* target, eastl::span<const ImWchar> excluded = {} ) -> void;

        MKT_NODISCARD auto GetFontPath( core::cstr file ) const -> filesystem::Path;
        MKT_NODISCARD auto AddInterfaceFont( const filesystem::Path &path, core::u32 faceIndex ) -> ImFont*;

    private:
        platform::IWindow* mWindow{ nullptr };
        eastl::unique_ptr<ImGuiRenderer> mRenderer{};

        filesystem::Path mFontDirectory{};
        filesystem::Path mLayoutFile{};
        eastl::string mPendingLayout{};

        // The interface font.
        eastl::optional<InterfaceFontRequest> mPendingInterfaceFont{};
        ImFont* mSelectedInterfaceFont{};
        ImFont* mStrongFont{};

        // The console's and the code editor's.
        eastl::optional<InterfaceFontRequest> mPendingConsoleFont{};
        ImFont *mConsoleFont{};
        core::f32 mConsoleFontScale{ 0.95f };
        ImFont *mCodeFont{};

        // The system's font for the language, one copy for all fonts, and the language it was looked up for.
        eastl::vector<char> mLanguageFont{};
        eastl::string_view mFontLanguage{};

        // Fonts loaded so far, by file.
        ankerl::unordered_dense::map<filesystem::Path, ImFont*> mImGuiFonts{};
    };
}

#endif// MIKOTO_IMGUI_IMGUI_SERVICE_HH
