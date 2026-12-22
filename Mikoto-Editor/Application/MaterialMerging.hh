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

#ifndef MIKOTO_APPLICATION_MATERIAL_MERGING_HH
#define MIKOTO_APPLICATION_MATERIAL_MERGING_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}// namespace mikoto::scene

namespace mikoto::editor {
    struct EditorState;

    /**
     * @brief How many materials the meshes under some actors use, and how many look different.
     *
     * Two materials look the same when SurfaceMaterial::GetSharingKey matches: models often
     * carry many copies of one material under different names.
     */
    struct MaterialCount {
        core::u32 mMaterials{};
        core::u32 mDistinct{};

        MKT_NODISCARD auto GetDuplicates() const -> core::u32 { return mMaterials - mDistinct; }
    };

    /** @brief Counts the materials of @p roots and every actor below them. */
    MKT_NODISCARD auto CountMaterials( const scene::World &world, eastl::span<const core::u64> roots ) -> MaterialCount;

    /**
     * @brief Points every mesh under @p roots that uses a duplicate at one material per look,
     * as one undo step. Editing that material then changes every mesh using it.
     */
    auto MergeIdenticalMaterials( EditorState &state, eastl::span<const core::u64> roots ) -> void;

    /**
     * @brief Offers to merge identical materials once models placed in the editor finish loading.
     *
     * Models placed together ( EditorState::mPlacedModels ) are offered at once, in a dialog that
     * explains what merging does.
     */
    class MaterialMergePrompt final {
    public:
        /** Watches the placed models and draws the dialog; call once per frame. */
        auto Draw( EditorState &state ) -> void;

    private:
        // [Internal usage]
        auto Watch( EditorState &state ) -> void;

    private:
        eastl::vector<core::u64> mOffered{};
        MaterialCount mCount{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_MATERIAL_MERGING_HH
