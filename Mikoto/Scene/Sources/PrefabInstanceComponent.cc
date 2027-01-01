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

#include <Scene/Component.hh>

namespace mikoto::scene {

    PrefabInstanceComponent::PrefabInstanceComponent( const filesystem::Path &source, eastl::string_view name )
        : mSourcePath{ source },
          mPrefabName{ name } {
    }

    auto PrefabInstanceComponent::SetSourcePath( const filesystem::Path &source ) -> void {
        mSourcePath = source;
    }

    auto PrefabInstanceComponent::SetPrefabName( eastl::string_view name ) -> void {
        mPrefabName = name;
    }

    auto PrefabInstanceComponent::Link( const core::u32 revision, eastl::vector<LinkedActor> actors ) -> void {
        mIsLinked = true;
        mRevision = revision;
        mActors = eastl::move( actors );
        mMissing.clear();
    }

    auto PrefabInstanceComponent::SetMissing( const eastl::string_view record ) -> void {
        mIsLinked = true;
        mActors.clear();
        mMissing = record;
    }

    auto PrefabInstanceComponent::IsLinked() const -> bool {
        return mIsLinked;
    }

    auto PrefabInstanceComponent::GetRevision() const -> core::u32 {
        return mRevision;
    }

    auto PrefabInstanceComponent::GetActors() -> eastl::vector<LinkedActor> & {
        return mActors;
    }

    auto PrefabInstanceComponent::GetActors() const -> const eastl::vector<LinkedActor> & {
        return mActors;
    }

    auto PrefabInstanceComponent::GetMissing() const -> const eastl::string & {
        return mMissing;
    }

    auto PrefabInstanceComponent::GetSourcePath() const -> const filesystem::Path & {
        return mSourcePath;
    }

    auto PrefabInstanceComponent::GetPrefabName() const -> eastl::string_view {
        return mPrefabName;
    }

}// namespace mikoto::scene
