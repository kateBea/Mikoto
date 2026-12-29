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

#ifndef MIKOTO_EDITOR_TAGS_AND_LAYERS_EDITOR_HH
#define MIKOTO_EDITOR_TAGS_AND_LAYERS_EDITOR_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/TagsAndLayers.hh>

namespace mikoto::editor {

    /** The project's tags and layers in Project Settings ( Unity's Tags and Layers ). Tags are
     * added and removed, not renamed, since actors keep the name they carry; layers are named in
     * their slots, the built-in ones fixed.
     */
    class TagsAndLayersEditor final {
    public:
        // Each returns the edited table in the frame it changes.

        MKT_NODISCARD auto DrawTags( const scene::TagsAndLayers &table, bool editable ) -> eastl::optional<scene::TagsAndLayers>;

        /** The layers' names, each beside a cell for every layer that it can collide with. */
        MKT_NODISCARD auto DrawLayers( const scene::TagsAndLayers &table, bool editable ) const -> eastl::optional<scene::TagsAndLayers>;

    private:
        eastl::string mNewTag{};
    };

    /** A layer in a list: its number, then its name when it has one. */
    MKT_NODISCARD auto GetLayerLabel( const scene::TagsAndLayers &table, core::u32 layer ) -> eastl::string;

    /** The project's layers as the choices of an open list; the picked one. Unnamed layers are left out, except @p current. */
    MKT_NODISCARD auto DrawLayerChoices( core::u32 current ) -> eastl::optional<core::u32>;

    /** The project's tags as the choices of an open list, no tag first; the picked one. */
    MKT_NODISCARD auto DrawTagChoices( eastl::string_view current ) -> eastl::optional<eastl::string>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_TAGS_AND_LAYERS_EDITOR_HH
