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

#ifndef MIKOTO_UI_UI_DATA_MODEL_HH
#define MIKOTO_UI_UI_DATA_MODEL_HH

#include <EASTL/deque.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/DataVariable.h>
#include <RmlUi/Core/Variant.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::ui {

    /** A record of a data list: named fields, read in documents as item.field. */
    struct UiDataRecord {
        ankerl::unordered_dense::map<eastl::string, Rml::Variant> mFields{};
    };

    /** A list documents walk with data-for; scripts size it and set its records' fields. */
    struct UiDataList {
        eastl::vector<UiDataRecord> mRecords{};
    };

    /** The data model of one document, declared in the document itself:
     *
     * @code{.html}
     *   <head>
     *       <data-model name="hud">
     *           <var name="health" value="100"/>
     *           <list name="items"/>
     *       </data-model>
     *   </head>
     * @endcode
     *
     * Variables hold any value scripts set ( numbers, text, booleans ); lists hold records with
     * any fields. Every data-event-* callback the document names ( data-event-click="pause()" ) is
     * bound too, and queued for scripts to take. The model is ours, so values survive a reload.
     */
    class UiDataModel final {
    public:
        UiDataModel() = default;
        UiDataModel( const UiDataModel & ) = delete;

        auto operator=( const UiDataModel & ) -> UiDataModel & = delete;

        /** Declares the variables and lists on a fresh RmlUi model before its document loads. */
        auto Bind( Rml::DataModelConstructor constructor, const eastl::vector<eastl::string> &variables,
            const eastl::vector<eastl::string> &lists, const eastl::vector<eastl::string> &events ) -> void;

        auto SetName( eastl::string name ) -> void { mName = eastl::move( name ); }

        auto SetValue( eastl::string_view name, Rml::Variant value ) -> void;

        auto SetListCount( eastl::string_view list, core::u32 count ) -> void;
        auto SetListValue( eastl::string_view list, core::u32 index, eastl::string_view field, Rml::Variant value ) -> void;

        /** Makes RmlUi re-read what changed since the last update, before it lays out. */
        auto Flush() -> void;

        /** Drops the RmlUi side ( the document closed ); values stay for a reload. */
        auto Unbind() -> void;

        MKT_NODISCARD auto GetName() const -> const eastl::string & { return mName; }

        /** The variables in the order they were declared or first set. */
        MKT_NODISCARD auto GetValues() const -> const ankerl::unordered_dense::map<eastl::string, Rml::Variant> & { return mValues; }
        MKT_NODISCARD auto GetLists() const -> const ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<UiDataList>> & { return mLists; }

        MKT_NODISCARD auto GetValue( eastl::string_view name ) const -> const Rml::Variant *;

        MKT_NODISCARD auto GetListCount( eastl::string_view list ) const -> core::u32;
        MKT_NODISCARD auto GetListValue( eastl::string_view list, core::u32 index, eastl::string_view field ) const -> const Rml::Variant *;

        /** Takes the oldest queued call of a data-event callback; its arguments, comma separated,
         * become the current argument. */
        MKT_NODISCARD auto TakeEvent( eastl::string_view name ) -> bool;
        MKT_NODISCARD auto GetEventArgument() const -> const eastl::string & { return mEventArgument; }

    private:
        // [Internal types]
        struct QueuedEvent {
            eastl::string mName{};
            eastl::string mArgument{};
        };

    private:
        eastl::string mName{};
        Rml::DataModelHandle mHandle{};
        ankerl::unordered_dense::map<eastl::string, Rml::Variant> mValues{};
        // Lists are bound to RmlUi by address: held apart, so adding one never moves another.
        ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<UiDataList>> mLists{};
        eastl::vector<eastl::string> mDirty{};
        eastl::deque<QueuedEvent> mEvents{};
        eastl::string mEventArgument{};
        bool mAllDirty{};
    };

    /** At most this many data-event calls wait to be taken per document; older ones drop. */
    inline constexpr core::usize kUiMaxQueuedEvents{ 256 };

}// namespace mikoto::ui

#endif// MIKOTO_UI_UI_DATA_MODEL_HH
