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

#ifndef MIKOTO_UI_RML_UI_SERVICE_HH
#define MIKOTO_UI_RML_UI_SERVICE_HH

#include <chrono>

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>
#include <Core/Types.hh>

#include <Platform/Event.hh>

#include <Ui/RmlInterfaces.hh>
#include <Ui/UiDocument.hh>
#include <Ui/UiTypes.hh>

namespace Rml {
    class Context;
}// namespace Rml

namespace mikoto::ui {

    /**
     * Owns RmlUi, which draws the game's interfaces. Each target ( the game's screen, a
     * world-space panel ) has its own RmlUi context; documents open on one.
     *
     * Runs on the render system's device and shows the asset registry's images, so both start
     * first. Worlds close their documents, so they end before it.
     *
     * A frame, in order:
     *  1. the layer showing a target feeds its input ( FeedInput ), before the world updates, so
     *     scripts see this frame's clicks;
     *  2. scripts change documents and their data;
     *  3. UpdateInterfaces lays out and records every target's draws, once per frame, after the
     *     world updated and before views render;
     *  4. a view's UI pass draws its target's list ( GetDrawList ).
     */
    class RmlUiService final : public core::ServiceBase, public core::Singleton<RmlUiService> {
    public:
        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** The image a target is drawn into: its size in pixels, dp scaled to its height.
         * @param heightInDp How many of them it is high. */
        auto SetTargetSize( UiTargetId target, core::uint2 size, core::f32 heightInDp = kUiReferenceHeight ) -> void;

        /** The world a target shows: documents of other worlds hide ( the edit world's during Play ). */
        auto SetTargetWorld( UiTargetId target, const scene::World *world ) -> void;

        /** Closes a target's documents and forgets it ( a world-space panel went away ). */
        auto RemoveTarget( UiTargetId target ) -> void;

        /** Closes a world's documents and its world panels' targets ( the world went away ). */
        auto RemoveWorld( const scene::World *world ) -> void;

        /** Keeps the window's key presses, releases and typed characters for the target that has
         * the keyboard; layers pass every event. */
        auto QueueEvent( const platform::Event &event ) -> void;

        /** Gives a target this frame's pointer, and the queued keys and gamepad navigation when it
         * has the keyboard; once per frame, before the world updates. A press beside the target ends
         * the typing in it. */
        auto FeedInput( UiTargetId target, const UiInputFrame &input ) -> void;

        /** Gives a target the queued keys and gamepad navigation alone ( FeedInput without the
         * keyboard, then this, when the keyboard's target is known later ). */
        auto FeedKeys( UiTargetId target ) -> void;

        /** Lays out and records every target. Call after the world updated and before views render;
         * later calls in the same frame return at once, and a view's UI pass calls it too, for
         * frames nobody did. */
        auto UpdateInterfaces() -> void;

        auto CloseDocument( UiDocumentId id ) -> void;
        auto CloseDocuments( const scene::World *world ) -> void;

        /** Opens the document's file again, keeping its data ( hot reload ). */
        auto ReloadDocument( UiDocumentId id ) -> void;

        /** The next documents read their style sheets and templates from disk again; open ones stay as they are. */
        static auto ForgetStyleSheets() -> void;

        /** Reloads every document opened from this path. */
        auto ReloadDocuments( eastl::string_view path ) -> void;

        /** Replaces a document built from RML text. */
        auto SetDocumentSource( UiDocumentId id, eastl::string source ) -> void;

        /** Reopens documents whose file changed on disk ( the editor turns it on ). */
        auto SetHotReload( bool enabled ) -> void { mHotReload = enabled; }

        /** RmlUi's element inspector, on the screen target. */
        auto SetDebuggerVisible( bool visible ) -> void;

        /** The pointer is over something of a document, or dragging one: games skip their own
         * clicks then. */
        MKT_NODISCARD auto WantsPointer( UiTargetId target ) const -> bool;

        /** The keyboard is typing into a document ( a text field has focus ). */
        MKT_NODISCARD auto WantsKeyboard( UiTargetId target ) const -> bool;

        MKT_NODISCARD auto GetDrawList( UiTargetId target ) const -> const UiDrawList *;

        MKT_NODISCARD auto OpenDocument( UiDocumentDescription description ) -> UiDocumentId;

        MKT_NODISCARD auto GetDocument( UiDocumentId id ) -> UiDocument *;

        /** The document an actor's component opened in a world; null when none is open. */
        MKT_NODISCARD auto FindDocument( const scene::World *world, core::u64 owner ) -> UiDocument *;
        MKT_NODISCARD auto GetDocuments() const -> const ankerl::unordered_dense::map<UiDocumentId, eastl::unique_ptr<UiDocument>> & { return mDocuments; }

        MKT_NODISCARD auto IsDebuggerVisible() const -> bool { return mDebuggerVisible; }

        ~RmlUiService() override = default;

    private:
        // [Internal types]
        struct Target {
            Rml::Context *mContext{};
            UiDrawList mDrawList{};
            core::uint2 mSize{};
            core::f32 mHeightInDp{};
            const scene::World *mWorld{};
            bool mButtonsDown[kUiMouseButtons]{};
            bool mPointerInside{};
        };

    private:
        // [Internal usage]
        auto LoadLanguageFont() -> void;
        auto ReloadChangedDocuments() -> void;
        auto LoadDocument( UiDocument &document ) -> void;
        auto FeedKeyboard( Rml::Context &context ) -> void;

        /** Of a whole target: the documents on it share them, as RmlUi doesn't tell which one it was. */
        auto AddProblems( UiTargetId target, const eastl::vector<eastl::string> &problems ) -> void;
        auto UnloadDocument( UiDocument &document ) -> void;

        MKT_NODISCARD auto GetTarget( UiTargetId target ) -> Target &;
        MKT_NODISCARD auto FindTarget( UiTargetId target ) const -> const Target *;
        MKT_NODISCARD auto IsShownOn( const UiDocument &document, const Target &target ) const -> bool;

    private:
        eastl::unique_ptr<RmlRenderInterface> mRenderInterface{};
        eastl::unique_ptr<RmlSystemInterface> mSystemInterface{};
        eastl::unique_ptr<RmlFileInterface> mFileInterface{};

        ankerl::unordered_dense::map<UiTargetId, Target> mTargets{};
        ankerl::unordered_dense::map<UiDocumentId, eastl::unique_ptr<UiDocument>> mDocuments{};
        UiDocumentId mNextDocument{ kNoUiDocument + 1 };

        // Keys and text since a keyboard target last took them. Layers feed before or after the
        // UI update, so what arrived since the last update stays one more; older input drops.
        eastl::vector<UiKeyStroke> mPendingKeys{};
        eastl::string mPendingText{};
        core::usize mFreshKeys{};     // the last ones, queued since the last update
        core::usize mFreshTextStart{};// where text queued since the last update starts

        // Models of closed documents ( context, model ), removed once RmlUi destroyed the documents.
        eastl::vector<eastl::pair<Rml::String, Rml::String>> mClosedModels{};

        core::u64 mModelGeneration{};
        core::u64 mUpdatedFrame{ ~core::u64{ 0 } };

        // The language that the fonts were last checked for.
        eastl::string_view mFontLanguage{};
        bool mHasLanguageFont{};

        // Debugger and hot reload.
        bool mDebuggerVisible{};
        bool mDebuggerReady{};
        bool mHotReload{};
        std::chrono::steady_clock::time_point mLastReloadCheck{};
    };

}// namespace mikoto::ui

#endif// MIKOTO_UI_RML_UI_SERVICE_HH
