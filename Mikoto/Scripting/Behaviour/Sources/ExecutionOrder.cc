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


#include <EASTL/vector.h>

#include <Scripting/Behaviour/ExecutionOrder.hh>

namespace mikoto::scripting {

    // Engine thread only, as the behaviour system that reads it; projects list few classes.
    static eastl::vector<ExecutionOrderEntry> sEntries{};

    auto ExecutionOrderTable::Set( eastl::span<const ExecutionOrderEntry> entries ) -> void {
        sEntries.assign( entries.begin(), entries.end() );
    }

    auto ExecutionOrderTable::Find( eastl::string_view className ) -> eastl::optional<core::i32> {
        for ( const auto &entry: sEntries ) {
            if ( entry.mClass == className ) {
                return entry.mOrder;
            }
        }

        return eastl::nullopt;
    }

}// namespace mikoto::scripting
