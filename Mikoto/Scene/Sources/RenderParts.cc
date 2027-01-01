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

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Systems/RenderParts.hh>

namespace mikoto::scene {

    auto FollowOwner( const TagComponent &owner, TagComponent &part ) -> void {
        if ( part.IsActive() != owner.IsActive() ) {
            part.SetActive( owner.IsActive() );
        }

        if ( part.IsStatic() != owner.IsStatic() ) {
            part.SetStatic( owner.IsStatic() );
        }

        if ( part.IsPickable() != owner.IsPickable() ) {
            part.SetPickable( owner.IsPickable() );
        }
    }

}// namespace mikoto::scene
