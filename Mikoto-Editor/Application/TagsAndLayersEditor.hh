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

#include <Core/Core.hh>

#include <Scene/TagsAndLayers.hh>

namespace mikoto::editor {

    /** The project's tags and layers in Project Settings ( Unity's Tags and Layers ). Tags are
     * added and removed, not renamed, since actors keep the name they carry; layers are named in
     * their slots, the built-in ones fixed.
     */
    class TagsAndLayersEditor final {
    public:
        /** Draws @p table; returns the edited table in the frame it changes. */
        MKT_NODISCARD auto Draw( const scene::TagsAndLayers &table, bool editable ) -> eastl::optional<scene::TagsAndLayers>;

    private:
        eastl::string mNewTag{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_TAGS_AND_LAYERS_EDITOR_HH
