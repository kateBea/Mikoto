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


#ifndef MIKOTO_EDITOR_APPLICATION_SETTINGS_FORM_HH
#define MIKOTO_EDITOR_APPLICATION_SETTINGS_FORM_HH

#include <type_traits>
#include <utility>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/ImGuiWidget.hh>

namespace mikoto::editor {

    /** What a slider goes from and to. */
    struct SettingRange {
        core::f32 mMinimum{};
        core::f32 mMaximum{ 1.0f };
        core::cstr mFormat{ "%.2f" };
        ImGuiSliderFlags mFlags{ ImGuiSliderFlags_AlwaysClamp }; /**< without it, larger numbers can be typed in */
    };

    /** The same for whole numbers. */
    struct SettingCountRange {
        core::u32 mMinimum{};
        core::u32 mMaximum{};
        core::cstr mFormat{ "%.0f" };
    };

    /** What a form does with its rows. */
    enum class SettingsFormMode : core::u8 {
        eDraw,
        eProbe, /**< only looks whether a value isn't the standard one */
        eReset, /**< brings all standard values back */
    };

    /** An entry of a list that explains itself. */
    struct SettingOption {
        core::cstr mKey{};
        core::cstr mHelpKey{};
        bool mIsAvailable{ true };
    };

    /**
     * Pages of settings: a name on the left, its control on the right, and an arrow that brings back the standard value
     * where another one is set. The special ones of a page wait behind Advanced. With a search the form leaves out every
     * row that doesn't match, so all pages can be drawn one after the other.
     *
     * Names and help are localization keys. A key may appear once on a page.
     */
    class SettingsForm final : public core::INonCopyable, public core::INonMoveable {
    public:
        // [Types]

        /** While this lives, rows can only be read if @p isEnabled is false. */
        class Enabled final : public core::INonCopyable, public core::INonMoveable {
        public:
            Enabled( SettingsForm &form, bool isEnabled );
            ~Enabled();

        private:
            SettingsForm &mForm;
            bool mWasEnabled{};
        };

    public:
        /** @param search Leaves out what doesn't match while it isn't empty. */
        explicit SettingsForm( const ImGuiTextFilter *search = nullptr );
        explicit SettingsForm( SettingsFormMode mode );
        ~SettingsForm();

        MKT_NODISCARD auto IsSearching() const -> bool;
        MKT_NODISCARD auto IsDrawing() const -> bool;

        /** Whether a value isn't the standard one, once the form went through its rows with eProbe or eReset. */
        MKT_NODISCARD auto HasCustomValues() const -> bool;

        /** Leaves out all that waits behind Advanced. */
        auto LeaveOutAdvanced() -> void;

        /** Whether anything was edited. */
        MKT_NODISCARD auto HasChanged() const -> bool;

        /** For what a page changes by itself, after an Action for example. */
        auto MarkChanged() -> void;

        /** Whether any row was drawn: without one, a search found nothing. */
        MKT_NODISCARD auto HasRows() const -> bool;

        // Structure.

        /**
         * What follows belongs to this page. Its name finds all its rows.
         * @param showsName Puts it over the first row, where several pages follow each other.
         */
        auto BeginPage( core::cstr nameKey, bool showsName = false ) -> void;

        /** A title over the rows that follow, if any of them is drawn. */
        auto Heading( core::cstr nameKey ) -> void;

        /** What follows on this page waits behind Advanced. */
        auto BeginAdvanced() -> void;

        // Rows. Each says whether its value was edited.

        auto Switch( core::cstr key, bool &value, bool standard, core::cstr helpKey = nullptr ) -> bool;

        /** Shows off, and can't be changed, where it isn't available; the value itself stays. */
        auto Switch( core::cstr key, bool &value, bool standard, core::cstr helpKey, bool isAvailable ) -> bool;

        auto Slider( core::cstr key, core::f32 &value, core::f32 standard, const SettingRange &range, core::cstr helpKey = nullptr ) -> bool;
        auto Count( core::cstr key, core::u32 &value, core::u32 standard, const SettingCountRange &range, core::cstr helpKey = nullptr ) -> bool;

        /** For what takes long to change: the value changes once the slider is let go. */
        auto CountOnRelease( core::cstr key, core::u32 &value, core::u32 standard, const SettingCountRange &range, core::cstr helpKey = nullptr ) -> bool;

        /** @param optionsKey The names of all values in their order, as ImGui::Combo wants them. */
        template<typename Enum>
        auto List( core::cstr key, Enum &value, std::type_identity_t<Enum> standard, core::cstr optionsKey, core::cstr helpKey = nullptr ) -> bool;

        /** @param options One for each value, in their order. */
        template<typename Enum>
        auto Choice( core::cstr key, Enum &value, std::type_identity_t<Enum> standard, eastl::span<const SettingOption> options ) -> bool;

        /**
         * A few names side by side, one of them picked.
         * @param selected The place of the picked one.
         * @param standard The same of the standard one; none if there is nothing to bring back.
         */
        auto Segments( core::cstr key, eastl::span<const imgui::widget::Segment> segments, core::usize &selected,
            eastl::optional<core::usize> standard = {}, core::cstr helpKey = nullptr ) -> bool;

        /**
         * Any other control.
         * @param draw Draws it with a hidden label, and says whether it was edited.
         * @param reset Brings back the standard value.
         */
        template<typename Draw, typename Reset>
        auto Row( core::cstr key, bool isStandard, core::cstr helpKey, Draw &&draw, Reset &&reset ) -> bool;

        /** A value that something other than a row edits, such as a Block. @param reset Brings back the standard value. */
        template<typename Reset>
        auto Value( bool isStandard, Reset &&reset ) -> void;

        /** Something to press. It doesn't count as an edit. */
        auto Action( core::cstr key, core::cstr buttonKey, core::cstr helpKey = nullptr ) -> bool;

        /** Something to read. */
        auto Metric( core::cstr key, const eastl::string &value, core::cstr helpKey = nullptr ) -> void;

        // Between rows, and not in a search.

        auto Note( const eastl::string &text ) -> void;
        auto Warning( const eastl::string &text ) -> void;

        template<typename Draw>
        auto Block( Draw &&draw ) -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto BeginRow( core::cstr key, core::cstr helpKey ) -> bool;

        /** @return Whether the standard value was asked for. */
        MKT_NODISCARD auto EndRow( bool isStandard ) -> bool;

        MKT_NODISCARD auto DrawList( core::usize &index, core::cstr optionsKey ) -> bool;
        MKT_NODISCARD auto DrawChoice( core::usize &index, eastl::span<const SettingOption> options ) -> bool;

        MKT_NODISCARD auto Matches( const eastl::string &name ) const -> bool;
        MKT_NODISCARD auto BeginBetweenRows() -> bool;

        auto OpenTable() -> void;
        auto CloseTable() -> void;
        auto DrawTitles() -> void;

    private:
        const ImGuiTextFilter *mSearch{};
        SettingsFormMode mMode{};

        // The page.
        core::cstr mPage{};
        core::cstr mPendingPage{};    /**< a search names it before its first row */
        core::cstr mPendingHeading{};
        bool mPageMatches{};
        bool mHeadingMatches{};
        bool mIsHidden{};             /**< behind Advanced */
        bool mLeavesOutAdvanced{};

        // The row.
        core::cstr mHelp{};
        bool mIsEnabled{ true };
        bool mIsTableOpen{};

        bool mHasChanged{};
        bool mHasRows{};
        bool mHasCustomValues{};
    };

    template<typename Enum>
    auto SettingsForm::List( const core::cstr key, Enum &value, const std::type_identity_t<Enum> standard, const core::cstr optionsKey, const core::cstr helpKey ) -> bool {
        auto index{ static_cast<core::usize>( value ) };
        const bool isEdited{ Row( key, value == standard, helpKey, [&] { return DrawList( index, optionsKey ); },
            [&] { index = static_cast<core::usize>( standard ); } ) };
        value = static_cast<Enum>( index );
        return isEdited;
    }

    template<typename Enum>
    auto SettingsForm::Choice( const core::cstr key, Enum &value, const std::type_identity_t<Enum> standard, const eastl::span<const SettingOption> options ) -> bool {
        auto index{ static_cast<core::usize>( value ) };
        const bool isEdited{ Row( key, value == standard, options[index].mHelpKey, [&] { return DrawChoice( index, options ); },
            [&] { index = static_cast<core::usize>( standard ); } ) };
        value = static_cast<Enum>( index );
        return isEdited;
    }

    template<typename Draw, typename Reset>
    auto SettingsForm::Row( const core::cstr key, const bool isStandard, const core::cstr helpKey, Draw &&draw, Reset &&reset ) -> bool {
        if ( !IsDrawing() ) {
            Value( isStandard, eastl::forward<Reset>( reset ) );
            return mMode == SettingsFormMode::eReset && !isStandard && !mIsHidden && mIsEnabled;
        }

        if ( !BeginRow( key, helpKey ) ) {
            return false;
        }

        bool isEdited{ draw() };

        if ( EndRow( isStandard ) ) {
            reset();
            isEdited = true;
        }

        mHasChanged |= isEdited;
        return isEdited;
    }

    template<typename Reset>
    auto SettingsForm::Value( const bool isStandard, Reset &&reset ) -> void {
        if ( IsDrawing() || isStandard || mIsHidden || !mIsEnabled ) {
            return;
        }

        mHasCustomValues = true;

        if ( mMode == SettingsFormMode::eReset ) {
            reset();
            mHasChanged = true;
        }
    }

    template<typename Draw>
    auto SettingsForm::Block( Draw &&draw ) -> void {
        if ( BeginBetweenRows() ) {
            draw();
        }
    }

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SETTINGS_FORM_HH
