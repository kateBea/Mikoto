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

#include <Ui/UiTypes.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    auto UiDrawList::UsesClipMask() const -> bool {
        return eastl::any_of( mCommands.begin(), mCommands.end(), []( const UiDrawCommand &command ) {
            return command.mKind == UiCommandKind::eClipMask;
        } );
    }

    auto UiDrawList::GetLayerCount() const -> u32 {
        u32 depth{};
        u32 deepest{};

        for ( const auto &command: mCommands ) {
            if ( command.mKind == UiCommandKind::ePushLayer ) {
                deepest = eastl::max( deepest, ++depth );
            }
            else if ( command.mKind == UiCommandKind::ePopLayer && depth > 0 ) {
                --depth;
            }
        }

        return deepest;
    }

}// namespace mikoto::ui
