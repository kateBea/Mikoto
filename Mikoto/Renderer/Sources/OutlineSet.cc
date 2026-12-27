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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/common.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/OutlineSet.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/OutlineComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // The one group a selection forms.
    static constexpr core::u32 kSelectionGroup{ 1 };

    static auto PushChildren( const scene::Actor &actor, eastl::vector<core::u64> &pending ) -> void {
        for ( const auto child: actor.GetComponent<scene::RelationComponent>().GetChildren() ) {
            pending.push_back( child );
        }
    }

    // An actor's render parts, like the letters of a text, are outlined as the actor is.
    static auto AddRenderParts( const scene::World &world, ankerl::unordered_dense::map<entt::entity, OutlineSet::Item> &items ) -> void {
        for ( const auto [entity, part, mesh]: world.GetRegistry().view<scene::RenderPartComponent, scene::MeshComponent>().each() ) {
            if ( const auto owner{ mesh.IsShadowOnly() ? items.end() : items.find( part.mOwner ) }; owner != items.end() ) {
                const auto item{ owner->second };
                items.try_emplace( entity, item );
            }
        }
    }

    auto OutlineSet::SetSelection( const scene::World *world, eastl::span<const core::u64> roots, const OutlineStyle &style ) -> void {
        MKT_BEGIN_PROFILER();

        const auto revision{ world ? world->GetHierarchyRevision() : 0 };
        const bool current{ mWorld == world && mHierarchyRevision == revision &&
                            roots.size() == mRoots.size() && eastl::equal( roots.begin(), roots.end(), mRoots.begin() ) };

        if ( current && !mStyles.empty() ) {
            mStyles.front() = style;
            return;
        }

        Clear();
        mWorld = world;
        mHierarchyRevision = revision;
        mRoots.assign( roots.begin(), roots.end() );
        const auto styleIndex{ AddStyle( style ) };

        if ( !world ) {
            return;
        }

        mPending.assign( roots.begin(), roots.end() );

        while ( !mPending.empty() ) {
            const auto *actor{ world->FindByID( mPending.back() ) };
            mPending.pop_back();

            if ( actor && mItems.try_emplace( actor->Get(), Item{ .mGroup = kSelectionGroup, .mStyle = styleIndex } ).second ) {
                PushChildren( *actor, mPending );
            }
        }

        AddRenderParts( *world, mItems );
    }

    auto OutlineSet::SetComponents( const scene::World *world ) -> void {
        MKT_BEGIN_PROFILER();
        Clear();

        if ( !world ) {
            return;
        }

        const auto &registry{ world->GetRegistry() };
        const auto outlines{ registry.view<scene::OutlineComponent, scene::TagComponent>() };
        mGroups.clear();

        for ( const auto [entity, outline, tag]: outlines.each() ) {
            if ( outline.mEnabled && tag.IsActive() ) {
                mGroups.push_back( outline.mGroup );
            }
        }

        if ( mGroups.empty() ) {
            return;
        }

        // Group numbers are any the user likes; the mask holds their rank, from 1.
        eastl::sort( mGroups.begin(), mGroups.end() );
        mGroups.erase( eastl::unique( mGroups.begin(), mGroups.end() ), mGroups.end() );

        for ( const auto [entity, outline, tag]: outlines.each() ) {
            if ( !outline.mEnabled || !tag.IsActive() ) {
                continue;
            }

            const auto rank{ eastl::lower_bound( mGroups.begin(), mGroups.end(), outline.mGroup ) - mGroups.begin() };
            const Item item{
                .mGroup = glm::min( core::as<core::u32>( rank ) + 1, kMaxOutlineGroups ),
                .mStyle = AddStyle( { .mColor = outline.mColor, .mWidth = outline.mWidth, .mBehindObjects = outline.mBehindObjects, .mFade = outline.mFade } ),
            };
            mPending.assign( 1, tag.GetGuid() );

            while ( !mPending.empty() ) {
                const auto *actor{ world->FindByID( mPending.back() ) };
                mPending.pop_back();

                if ( !actor || ( actor->Get() != entity && registry.any_of<scene::OutlineComponent>( actor->Get() ) ) ) {
                    continue;
                }

                if ( mItems.try_emplace( actor->Get(), item ).second ) {
                    PushChildren( *actor, mPending );
                }
            }
        }

        AddRenderParts( *world, mItems );
    }

    auto OutlineSet::Clear() -> void {
        mItems.clear();
        mStyles.clear();
        mRoots.clear();
        mWorld = nullptr;
    }

    auto OutlineSet::IsEmpty() const -> bool {
        return mItems.empty();
    }

    auto OutlineSet::DependsOnVisibility() const -> bool {
        return eastl::any_of( mStyles.begin(), mStyles.end(), []( const OutlineStyle &style ) { return style.mBehindObjects < 1.0f; } );
    }

    auto OutlineSet::GetMaxWidth() const -> core::f32 {
        core::f32 width{ kMinOutlineWidth };

        for ( const auto &style: mStyles ) {
            width = glm::max( width, style.mWidth );
        }

        return width;
    }

    auto OutlineSet::Find( entt::entity entity ) const -> const Item * {
        const auto found{ mItems.find( entity ) };
        return found == mItems.end() ? nullptr : &found->second;
    }

    auto OutlineSet::GetStyles() const -> const eastl::vector<OutlineStyle> & {
        return mStyles;
    }

    auto OutlineSet::GetItems() const -> const ankerl::unordered_dense::map<entt::entity, Item> & {
        return mItems;
    }

    auto OutlineSet::AddStyle( const OutlineStyle &style ) -> core::u32 {
        const auto sanitized{ OutlineStyle{
            .mColor = glm::clamp( style.mColor, core::float4{ 0.0f }, core::float4{ 1.0f } ),
            .mWidth = glm::clamp( style.mWidth, kMinOutlineWidth, kMaxOutlineWidth ),
            .mBehindObjects = glm::clamp( style.mBehindObjects, 0.0f, 1.0f ),
            .mFade = glm::clamp( style.mFade, 0.0f, 1.0f ),
        } };
        const auto found{ eastl::find( mStyles.begin(), mStyles.end(), sanitized ) };
        const auto index{ core::as<core::u32>( found - mStyles.begin() ) };

        if ( found == mStyles.end() ) {
            // Past the limit, new styles share the last one.
            if ( mStyles.size() == kMaxOutlineStyles ) {
                return kMaxOutlineStyles - 1;
            }

            mStyles.push_back( sanitized );
        }

        return index;
    }
}// namespace mikoto::renderer
