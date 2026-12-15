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


#ifndef MIKOTO_EDITOR_BEHAVIOUR_FIELDS_EDITOR_HH
#define MIKOTO_EDITOR_BEHAVIOUR_FIELDS_EDITOR_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>

#include <Scripting/Behaviour/BehaviourSchema.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** Drag payloads of files the Content Browser offers only to script fields. */
    inline constexpr const char *kAudioDragPayload{ "CONTENT_BROWSER_AUDIO" };
    inline constexpr const char *kScriptableAssetDragPayload{ "MIKOTO_SCRIPTABLE_ASSET" };

    /**
     * Draws a script class's saved fields from its schema, as Unity's Inspector draws a
     * MonoBehaviour: headers, tooltips, sliders for Range, text boxes for Multiline, enums as
     * combos, and drop targets for actors ( Hierarchy ) and assets ( Content Browser ). Used by
     * behaviours in the Inspector and by scriptable asset files.
     */
    class BehaviourFieldsEditor final {
    public:
        /** Draws @p schema's visible fields with the values of @p fields ( the saved JSON object;
         * missing fields show their default ). Returns the edited JSON in the frame a field
         * changes. @p world names referenced actors; it may be null.
         */
        MKT_NODISCARD static auto Draw( const scripting::BehaviourSchema &schema, eastl::string_view fields, const scene::World *world ) -> eastl::optional<eastl::string>;

        /** A field name as a label, as Unity does: "mMoveSpeed" and "moveSpeed" read "Move Speed". */
        MKT_NODISCARD static auto MakeLabel( eastl::string_view name ) -> eastl::string;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_BEHAVIOUR_FIELDS_EDITOR_HH
