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
#include <EASTL/utility.h>

#include <Scene/GeometryChanges.hh>

namespace mikoto::scene {

    auto GeometryChanges::Notify( entt::entity entity, bool membership ) -> void {
        BumpRevision();
        if ( mChanges.size() == kMaxRetainedChanges ) {
            mChanges.clear();
        }
        mChanges.push_back( { .mRevision = GetRevision(), .mEntity = entity, .mMembership = membership } );
    }

    auto GeometryChanges::NotifyMoved( const entt::entity entity ) -> void {
        mMoved.push_back( entity );
    }

    auto GeometryChanges::ClearMoved() -> void {
        mMoved.clear();
    }

    auto GeometryChanges::GetMoved() const -> eastl::span<const entt::entity> {
        return mMoved;
    }

    auto GeometryChanges::GetChangesSince( Revision cursor, bool &reset ) const -> eastl::span<const GeometryChange> {
        reset = cursor == 0 || cursor > GetRevision() ||
                ( cursor != GetRevision() && ( mChanges.empty() || cursor < mChanges.front().mRevision - 1 ) );
        if ( reset || cursor == GetRevision() ) {
            return {};
        }
        const auto first{ eastl::upper_bound( mChanges.begin(), mChanges.end(), cursor,
            []( Revision revision, const GeometryChange &change ) {
                return revision < change.mRevision;
            } ) };
        return { first, mChanges.end() };
    }

    GeometryChangeSource::GeometryChangeSource( const GeometryChangeSource & ) {
    }

    GeometryChangeSource::GeometryChangeSource( GeometryChangeSource &&other ) noexcept
        : mGeometryChanges{ eastl::move( other.mGeometryChanges ) },
          mGeometryEntity{ other.mGeometryEntity } {
        other.mGeometryEntity = entt::null;
    }

    auto GeometryChangeSource::operator=( const GeometryChangeSource &other ) -> GeometryChangeSource & {
        if ( this != &other ) {
            NotifyGeometryChanged();
        }
        return *this;
    }

    auto GeometryChangeSource::operator=( GeometryChangeSource &&other ) noexcept -> GeometryChangeSource & {
        if ( this != &other ) {
            NotifyGeometryChanged();
            if ( other.mGeometryEntity != entt::null ) {
                mGeometryChanges = eastl::move( other.mGeometryChanges );
                mGeometryEntity = other.mGeometryEntity;
                other.mGeometryEntity = entt::null;
            }
        }
        return *this;
    }

    auto GeometryChangeSource::BindGeometryChanges( const eastl::shared_ptr<GeometryChanges> &changes, entt::entity entity ) -> void {
        mGeometryChanges = changes;
        mGeometryEntity = entity;
    }

    auto GeometryChangeSource::NotifyGeometryChanged( bool membership ) const -> void {
        if ( const auto changes{ mGeometryChanges.lock() } ) {
            changes->Notify( mGeometryEntity, membership );
        }
    }

    auto GeometryChangeSource::NotifyMoved() const -> void {
        if ( const auto changes{ mGeometryChanges.lock() } ) {
            changes->NotifyMoved( mGeometryEntity );
        }
    }
}// namespace mikoto::scene
