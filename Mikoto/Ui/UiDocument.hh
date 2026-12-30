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

#ifndef MIKOTO_UI_UI_DOCUMENT_HH
#define MIKOTO_UI_UI_DOCUMENT_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <RmlUi/Core/EventListener.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Ui/UiDataModel.hh>
#include <Ui/UiTypes.hh>

namespace Rml {
    class Element;
    class ElementDocument;
}// namespace Rml

namespace mikoto::scene {
    class World;
}// namespace mikoto::scene

namespace mikoto::ui {

    /** What to open and where it shows. */
    struct UiDocumentDescription {
        eastl::string mPath{};  /**< .rml, relative to the project ( or engine:/... ) */
        eastl::string mSource{}; /**< RML text to open instead of the file ( built by scripts ) */

        // Where it shows.
        UiTargetId mTarget{ kScreenTarget };
        const scene::World *mWorld{}; /**< shows only while its target shows this world; null: always */
        core::u64 mOwner{};          /**< the actor whose UiDocumentComponent opened it; 0: scripts */

        core::i32 mOrder{};          /**< higher draws over lower */
        bool mVisible{ true };
    };

    /** An open RML document, with the element calls scripts make by id. Events are polled: a
     * click, change or submit is seen during the frame it happened, by the element and each
     * parent of it that has an id. */
    class UiDocument final : public Rml::EventListener {
    public:
        explicit UiDocument( UiDocumentId id, UiDocumentDescription description );

        UiDocument( const UiDocument & ) = delete;

        auto operator=( const UiDocument & ) -> UiDocument & = delete;

        auto SetVisible( bool visible ) -> void;
        auto SetOrder( core::i32 order ) -> void;

        auto Remove( eastl::string_view id ) -> void;
        auto SetRml( eastl::string_view id, eastl::string_view rml ) -> void;
        auto SetText( eastl::string_view id, eastl::string_view text ) -> void;

        /** Adds markup at the end of an element. Nothing happens when the element doesn't exist. */
        auto AppendRml( eastl::string_view id, eastl::string_view rml ) -> void;

        /** Takes back a style set by a script, so the style sheet decides again. */
        auto ClearStyle( eastl::string_view id, eastl::string_view property ) -> void;
        auto SetClass( eastl::string_view id, eastl::string_view name, bool enabled ) -> void;
        auto SetStyle( eastl::string_view id, eastl::string_view property, eastl::string_view value ) -> void;
        auto SetAttribute( eastl::string_view id, eastl::string_view name, eastl::string_view value ) -> void;

        auto SetFormValue( eastl::string_view id, eastl::string_view value ) -> void;

        auto Focus( eastl::string_view id ) -> void;
        auto ScrollTo( eastl::string_view id ) -> void;

        auto ProcessEvent( Rml::Event &event ) -> void override;

        MKT_NODISCARD auto GetId() const -> UiDocumentId { return mId; }
        MKT_NODISCARD auto GetModel() -> UiDataModel & { return mModel; }
        MKT_NODISCARD auto IsLoaded() const -> bool { return mDocument != nullptr; }
        MKT_NODISCARD auto GetDescription() const -> const UiDocumentDescription & { return mDescription; }

        MKT_NODISCARD auto IsVisible() const -> bool { return mDescription.mVisible; }

        MKT_NODISCARD auto Exists( eastl::string_view id ) const -> bool;

        MKT_NODISCARD auto GetRml( eastl::string_view id ) const -> eastl::string;

        MKT_NODISCARD auto HasClass( eastl::string_view id, eastl::string_view name ) const -> bool;
        MKT_NODISCARD auto GetAttribute( eastl::string_view id, eastl::string_view name ) const -> eastl::string;

        /** Inputs, selects and text areas: what the player entered. */
        MKT_NODISCARD auto GetFormValue( eastl::string_view id ) const -> eastl::string;

        /** Whether it happened since the last frame. */
        MKT_NODISCARD auto WasClicked( eastl::string_view id ) const -> bool;
        /** The innermost element with an id that was clicked since the last frame; empty for none. */
        MKT_NODISCARD auto FindClicked() const -> eastl::string_view;
        MKT_NODISCARD auto WasChanged( eastl::string_view id ) const -> bool;
        MKT_NODISCARD auto WasSubmitted( eastl::string_view id ) const -> bool;

        /** The document in RmlUi; null while it isn't loaded. */
        MKT_NODISCARD auto GetRoot() const -> Rml::ElementDocument * { return mDocument; }

        /** What RmlUi had to say about its files since it was opened, as errors and warnings. */
        MKT_NODISCARD auto GetProblems() const -> const eastl::vector<eastl::string> & { return mProblems; }

        /** The document's current RML, its body only ( a script-built UI baked to a file ). */
        MKT_NODISCARD auto GetDocumentRml() const -> eastl::string;

        ~UiDocument() override;

    private:
        // [Internal types]
        friend class RmlUiService;

        enum class EventKind : core::u8 {
            eClick,
            eChange,
            eSubmit,
        };

        struct RecordedEvent {
            eastl::string mElement{};
            EventKind mKind{};
        };

    private:
        // [Internal usage]

        // The service attaches and detaches the RmlUi document.
        auto Attach( Rml::ElementDocument *document ) -> void;
        auto Detach() -> void;
        auto ClearEvents() -> void { mEvents.clear(); }
        auto ApplyVisibility( bool worldShown ) -> void;

        MKT_NODISCARD auto Find( eastl::string_view id ) const -> Rml::Element *;
        MKT_NODISCARD auto HasEvent( eastl::string_view id, EventKind kind ) const -> bool;

    private:
        UiDocumentId mId{};
        UiDocumentDescription mDescription{};

        // Its document and data in RmlUi.
        Rml::ElementDocument *mDocument{};
        UiDataModel mModel{};
        Rml::String mModelName{};// the model's name in its RmlUi context

        std::filesystem::file_time_type mWriteTime{};// the file's when it was read ( hot reload )

        eastl::vector<RecordedEvent> mEvents{};
        eastl::vector<eastl::string> mProblems{};
        bool mWorldShown{ true };
    };

}// namespace mikoto::ui

#endif// MIKOTO_UI_UI_DOCUMENT_HH
