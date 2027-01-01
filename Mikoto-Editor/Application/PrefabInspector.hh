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

#ifndef MIKOTO_APPLICATION_PREFAB_INSPECTOR_HH
#define MIKOTO_APPLICATION_PREFAB_INSPECTOR_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Application/PrefabEditing.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /**
     * What the Inspector says about prefabs: a card for the one that the actor is in, and marks on values that differ.
     *
     * Rows that PropertyWidgets draws are marked where they are. What no row was found for is listed below its component.
     */
    class PrefabInspector final {
    public:
        /** Looks the actor's prefab up and draws its card, if it is in one. */
        auto DrawCard( EditorState &state, const scene::Actor &actor ) -> void;

        /** Before a component is drawn, by the key that files have for it, and after. */
        auto BeginComponent( eastl::string_view key ) -> void;
        auto EndComponent( EditorState &state ) -> void;

        /** Within a component: after its header, and after its rows. */
        auto MarkHeader( const ImVec2 &minimum, const ImVec2 &maximum ) const -> void;
        auto DrawOtherValues() -> void;

    private:
        // [Internal usage]
        auto DrawChanges( EditorState &state ) -> void;
        auto DrawCopyNote( EditorState &state ) -> void;

    private:
        // Copied, because the Inspector's own rows may change what it was looked up for.
        PlacedPrefab mPrefab{};
        core::u64 mActor{};

        // Of the component that is drawn.
        eastl::vector<scene::PrefabChange> mChanges{};
        eastl::vector<MarkedProperty> mMarks{};
        eastl::optional<MarkedProperties> mScope{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_PREFAB_INSPECTOR_HH
