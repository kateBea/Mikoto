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

#ifndef MIKOTO_EDITOR_DECAL_INSPECTOR_HH
#define MIKOTO_EDITOR_DECAL_INSPECTOR_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/RenderingComponents.hh>

namespace mikoto::editor {

    struct EditorState;

    /** Drag payload of a decal asset ( .mktdecal ) from the Content Browser: its UTF-8 path. */
    inline constexpr const char *kDecalDragPayload{ "CONTENT_BROWSER_DECAL" };

    /**
     * The Inspector's decal section and the mesh's decal layers. A decal with an asset edits the
     * asset ( saved as it changes, shared by every decal using it ); one without edits its own look.
     */
    class DecalInspector final {
    public:
        /** True in the frame a value of the component changed. @p actorID is the decal's actor,
         * for "Place on surface". */
        static auto DrawDecal( scene::DecalComponent &decal, EditorState &state, core::u64 actorID ) -> bool;

        /** A mesh's decal options: whether it is a mesh decal, else the decal layers it receives; true in the frame they changed. */
        static auto DrawMeshDecals( scene::MeshComponent &mesh ) -> bool;

        /** A material's "Receive decals": the decal channels it takes ( material::SurfaceMaterial's
         * decal channels ), as presets and one checkbox per channel; true in the frame they changed. */
        static auto DrawDecalResponse( core::u32 &channels, bool header = true ) -> bool;

        /** One checkbox per decal layer ( scene::kDecalLayer* ) under the ImGui ID @p id; true in the frame they changed. */
        static auto DrawDecalLayers( const char *id, core::u32 &layers ) -> bool;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_DECAL_INSPECTOR_HH
