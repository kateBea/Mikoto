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

#ifndef MIKOTO_RENDERER_OUTLINE_SET_HH
#define MIKOTO_RENDERER_OUTLINE_SET_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>
#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    /** Outline widths are in pixels of the rendered image. */
    inline constexpr core::f32 kMinOutlineWidth{ 1.0f };
    inline constexpr core::f32 kMaxOutlineWidth{ 1000.0f };

    /** Groups and styles fit the outline mask's half floats, which hold integers up to 2048. */
    inline constexpr core::u32 kMaxOutlineGroups{ 2048 };
    inline constexpr core::u32 kMaxOutlineStyles{ 2048 };

    /** How one outline looks. Matches OutlineStyle in base/Outline_Helpers.slang. */
    struct OutlineStyle {
        core::float4 mColor{ 1.0f };
        core::f32 mWidth{ kMinOutlineWidth };
        core::f32 mBehindObjects{ 1.0f }; /**< how much of the line's opacity stays where something is in front */
        core::f32 mFade{};                /**< how much of its opacity is gone where the line ends */
        core::f32 mPadding{};

        auto operator==( const OutlineStyle &other ) const -> bool = default;
    };

    /**
     * The actors one outline pass draws around, and how. Actors of one group share a single
     * outline around all of them; where two groups touch, the higher group's line is drawn
     * over the lower one. Each stretch of a group's outline takes the style of its nearest actor.
     */
    class OutlineSet {
    public:
        /** An outlined actor and the look of its outline. */
        struct Item {
            core::u32 mGroup{}; /**< from 1; 0 is the background */
            core::u32 mStyle{}; /**< index in GetStyles() */
        };

        /** The actors @p roots and everything below them as one group: the editor's selection. */
        auto SetSelection( const scene::World *world, eastl::span<const core::u64> roots, const OutlineStyle &style ) -> void;

        /** Every active OutlineComponent of @p world. One on an actor covers the actors below it,
         * except those with an OutlineComponent of their own.
         */
        auto SetComponents( const scene::World *world ) -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto IsEmpty() const -> bool;

        /** Whether some line looks different behind objects, so what is visible has to be known. */
        MKT_NODISCARD auto DependsOnVisibility() const -> bool;

        MKT_NODISCARD auto GetMaxWidth() const -> core::f32;
        MKT_NODISCARD auto Find( entt::entity entity ) const -> const Item *;
        MKT_NODISCARD auto GetStyles() const -> const eastl::vector<OutlineStyle> &;
        MKT_NODISCARD auto GetItems() const -> const ankerl::unordered_dense::map<entt::entity, Item> &;

    private:
        // [Internal usage]
        auto AddStyle( const OutlineStyle &style ) -> core::u32;

    private:
        ankerl::unordered_dense::map<entt::entity, Item> mItems{};
        eastl::vector<OutlineStyle> mStyles{};

        // What the selection was gathered from; the walk runs again only when it changes.
        const scene::World *mWorld{};
        core::u64 mHierarchyRevision{};
        eastl::vector<core::u64> mRoots{};

        // Scratch, kept to avoid allocating every frame.
        eastl::vector<core::u64> mPending{};
        eastl::vector<core::u32> mGroups{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_OUTLINE_SET_HH
