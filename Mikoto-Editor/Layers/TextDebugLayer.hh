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

#ifndef MIKOTO_EDITOR_TEXT_DEBUG_LAYER_HH
#define MIKOTO_EDITOR_TEXT_DEBUG_LAYER_HH

#include <EASTL/array.h>
#include <EASTL/string.h>

#include <Engine/Layer.hh>

#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/World.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::editor {
    /** A page of Unicode and emoji in a scene of its own, to look at letters closely and to load the renderer with many. */
    class TextDebugLayer final : public engine::ILayer {
    public:
        TextDebugLayer();

        auto OnCreate() -> void override;
        auto OnDestroy() -> void override;
        auto OnRender( float deltaTime ) -> void override;
        auto OnUpdate( core::f32 timeStep ) -> void override;
        auto OnEvent( platform::Event& event ) -> void override;

        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

    private:
        // [Internal usage]
        auto UpdateText() -> void;
        auto ReloadSample() -> void;

    private:
        eastl::string mName{};

        // A scene of its own with one text.
        eastl::unique_ptr<scene::World> mScene{};
        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        scene::SceneCamera mCamera{};
        eastl::array<renderer::FontHandle, 2> mFonts{};
        entt::entity mEntity{ entt::null };

        eastl::string mError{};

        // The text on show.
        eastl::string mContents{};
        eastl::string mSample{};
        core::u32 mSampleLines{};

        // How it is drawn.
        core::i32 mFontIndex{};
        core::i32 mRepetitions{ 12 };
        core::f32 mFontSize{ 20.0f };
        core::f32 mScroll{};
        text::TextStyle mStyle{ .mColor = { 0.8f, 0.9f, 1.0f, 1.0f }, .mOutlineColor = { 0.2f, 0.1f, 0.6f, 1.0f } };

        bool mVisible{ true };
    };
}// namespace mikoto::editor

#endif

