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

#include <Scene/Components/ScriptingComponents.hh>

namespace mikoto::scene {

    auto BehaviourComponent::Add( BehaviourSlot slot ) -> BehaviourSlot & {
        slot.mId = mNextId++;
        ++mRevision;
        return mSlots.emplace_back( eastl::move( slot ) );
    }

    auto BehaviourComponent::Restore( BehaviourSlot slot ) -> void {
        // A saved id stays: references in other saved data and undo snapshots name it.
        if ( slot.mId == 0 || Find( slot.mId ) ) {
            slot.mId = mNextId;
        }

        mNextId = eastl::max( mNextId, slot.mId + 1 );
        ++mRevision;
        mSlots.push_back( eastl::move( slot ) );
    }

    auto BehaviourComponent::Remove( core::u64 id ) -> bool {
        const auto removed{ eastl::erase_if( mSlots, [id]( const BehaviourSlot &slot ) { return slot.mId == id; } ) };
        mRevision += removed;
        return removed != 0;
    }

    auto BehaviourComponent::Move( core::u64 id, core::usize index ) -> bool {
        const auto found{ eastl::find_if( mSlots.begin(), mSlots.end(), [id]( const BehaviourSlot &slot ) { return slot.mId == id; } ) };

        if ( found == mSlots.end() ) {
            return false;
        }

        auto slot{ eastl::move( *found ) };
        mSlots.erase( found );
        mSlots.insert( mSlots.begin() + eastl::min( index, mSlots.size() ), eastl::move( slot ) );
        ++mRevision;
        return true;
    }

    auto BehaviourComponent::Find( core::u64 id ) -> BehaviourSlot * {
        const auto found{ eastl::find_if( mSlots.begin(), mSlots.end(), [id]( const BehaviourSlot &slot ) { return slot.mId == id; } ) };
        return found != mSlots.end() ? &*found : nullptr;
    }

    auto BehaviourComponent::Find( core::u64 id ) const -> const BehaviourSlot * {
        return const_cast<BehaviourComponent *>( this )->Find( id );
    }

    auto BehaviourComponent::GetSlots() const -> eastl::span<const BehaviourSlot> {
        return { mSlots.data(), mSlots.size() };
    }

    auto BehaviourComponent::Assign( core::u64 id, scripting::ScriptLanguage language, const filesystem::Path &source, eastl::string_view className ) -> bool {
        auto *slot{ Find( id ) };

        if ( !slot ) {
            return false;
        }

        // Another class has other fields: saved values would only be noise.
        if ( slot->mLanguage != language || slot->mClassName != className || slot->mSource.GetAbsolute() != source.GetAbsolute() ) {
            slot->mFields = "{}";
        }

        slot->mLanguage = language;
        slot->mSource = source;
        slot->mClassName = className;
        ++mRevision;
        return true;
    }

    auto BehaviourComponent::SetEnabled( core::u64 id, bool enabled ) -> bool {
        auto *slot{ Find( id ) };

        if ( slot ) {
            slot->mEnabled = enabled;
        }

        return slot != nullptr;
    }

    auto BehaviourComponent::SetFields( core::u64 id, eastl::string_view fields ) -> bool {
        auto *slot{ Find( id ) };

        if ( slot ) {
            slot->mFields = fields;
        }

        return slot != nullptr;
    }

    auto BehaviourComponent::GetRevision() const -> core::u64 {
        return mRevision;
    }
}// namespace mikoto::scene
