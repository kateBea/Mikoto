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

#ifndef MIKOTO_EDITOR_APPLICATION_PROPERTY_WIDGETS_HH
#define MIKOTO_EDITOR_APPLICATION_PROPERTY_WIDGETS_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** Label, round slider and exact numeric input. Hidden labels reuse an enclosing row.
     * Equal bounds leave exact input unrestricted; FLT_MAX uses a practical slider track.
     * clampInput applies the supplied limits to manual edits when the caller requires it.
     */
    auto DrawFloatProperty( eastl::string_view label, core::f32 *value, const core::float2 &bounds = { 0, 0 },
        eastl::string_view format = "%.3f", bool clampInput = false ) -> bool;

    /** Label and a combo across the value column; items are "\0"-separated as for ImGui::Combo. */
    auto DrawComboProperty( eastl::string_view label, int *index, core::cstr items ) -> bool;

    /** Label and a swatch across the value column; clicking it opens a colour picker. */
    auto DrawColorProperty( eastl::string_view label, core::f32 *rgb ) -> bool;

    /** Per-axis property rows keep vectors editable without squeezing their numeric fields. */
    auto DrawFloatVectorProperty( eastl::string_view label, core::f32 *values, core::u32 count,
        const core::float2 &bounds = { 0, 0 }, eastl::string_view format = "%.3f", bool clampInput = false ) -> bool;

    /** A table of properties across the window: names on the left, values on the right.
     * @return Whether it can be filled; close it with ImGui::EndTable. */
    auto BeginPropertyTable( core::cstr id ) -> bool;

    /** Starts the next row. The item drawn after it fills the value column; give it a hidden label.
     * @p help shows over the name. */
    auto NextProperty( eastl::string_view name, eastl::string_view help = {} ) -> void;

    /** A row whose name and help are localization keys, with a number, a switch or a line of text. */
    auto DrawFloatRow( core::cstr nameKey, core::f32 &value, const core::float2 &bounds, eastl::string_view format = "%.3f",
        bool clampInput = false, core::cstr helpKey = nullptr ) -> bool;
    auto DrawSwitchRow( core::cstr nameKey, bool &value, core::cstr helpKey = nullptr ) -> bool;
    auto DrawTextRow( core::cstr nameKey, eastl::string &text, core::cstr helpKey = nullptr ) -> bool;

    /**
     * Draws a control's name in the left column and makes the control fill the right one, aligned with
     * the properties above. Pass the result as the control's label:
     * ImGui::ColorEdit4( PropertyLabel( name ).c_str(), color ). A hidden label ( "##..." ) comes back
     * as it is and draws nothing.
     *
     * @param label Name, with an optional ImGui ID after "##" or "###".
     * @param reserved Room left free to the right of the control, for a button after it.
     */
    MKT_NODISCARD auto PropertyLabel( eastl::string_view label, core::f32 reserved = 0.0f ) -> eastl::string;

    /** The same for a control right after its name, in toolbars and graph nodes; zero keeps its own width. */
    MKT_NODISCARD auto InlineLabel( eastl::string_view label, core::f32 width = 0.0f ) -> eastl::string;

    /** A file's path as text; an item dragged from the content browser with this payload type fills it in. */
    auto DrawPathProperty( core::cstr label, filesystem::Path &path, core::cstr payloadType, core::cstr helpKey ) -> bool;

    /** A switch in a property list: its name on the left, the switch where the values start. Both show
     * the tooltip that follows. */
    auto DrawSwitchProperty( eastl::string_view label, bool &value ) -> bool;

    /** A switch right after its name, for toolbars and graph nodes. */
    auto DrawInlineSwitch( eastl::string_view label, bool &value ) -> bool;

    /** A line of text, as long as an ImGui input holds. */
    auto EditText( core::cstr label, eastl::string &text ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PROPERTY_WIDGETS_HH
