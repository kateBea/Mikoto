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

#ifndef MIKOTO_SCENE_GEOMETRY_CHANGES_HH
#define MIKOTO_SCENE_GEOMETRY_CHANGES_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>
#include <EASTL/weak_ptr.h>

#include <entt/entity/entity.hpp>

#include <Core/Core.hh>

namespace mikoto::scene {

    /** An actor whose mesh, material or place changed, or that came or went. */
    struct GeometryChange {
        core::RevisionTracked::Revision mRevision{};
        entt::entity mEntity{ entt::null };
        bool mMembership{};
    };

    /**
     * Each renderer owns a cursor, so consuming changes in one view cannot
     * hide them from another view. A bounded journal avoids retaining edits
     * indefinitely for closed/hidden views; lagging consumers rebuild once.
     */
    class GeometryChanges final : public core::RevisionTracked {
    public:
        auto Notify( entt::entity entity, bool membership ) -> void;

        /** An actor got another place relative to its parent. The world works out the rest ( World::UpdateWorldTransformations ). */
        auto NotifyMoved( entt::entity entity ) -> void;
        auto ClearMoved() -> void;

        /**
         * The span is borrowed until the next Notify. reset means the cursor
         * predates retained history and the consumer must enumerate its scene.
         */
        MKT_NODISCARD auto GetChangesSince( Revision cursor, bool &reset ) const -> eastl::span<const GeometryChange>;

        /** Each actor once; some may be gone by now. */
        MKT_NODISCARD auto GetMoved() const -> eastl::span<const entt::entity>;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxRetainedChanges{ 65'536 };

    private:
        eastl::vector<GeometryChange> mChanges{};
        eastl::vector<entt::entity> mMoved{};
    };

    /**
     * Copies of authoring components start unbound. Assigning authoring data
     * preserves the destination binding; EnTT storage moves transfer identity.
     */
    class GeometryChangeSource {
    public:
        GeometryChangeSource() = default;
        GeometryChangeSource( const GeometryChangeSource &other );
        GeometryChangeSource( GeometryChangeSource &&other ) noexcept;

        auto operator=( const GeometryChangeSource &other ) -> GeometryChangeSource &;
        auto operator=( GeometryChangeSource &&other ) noexcept -> GeometryChangeSource &;

        auto BindGeometryChanges( const eastl::shared_ptr<GeometryChanges> &changes, entt::entity entity ) -> void;

    protected:
        auto NotifyGeometryChanged( bool membership = true ) const -> void;
        auto NotifyMoved() const -> void;

    private:
        eastl::weak_ptr<GeometryChanges> mGeometryChanges{};
        entt::entity mGeometryEntity{ entt::null };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_GEOMETRY_CHANGES_HH
