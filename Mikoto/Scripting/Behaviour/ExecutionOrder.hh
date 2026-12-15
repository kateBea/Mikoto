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


#ifndef MIKOTO_SCRIPTING_EXECUTION_ORDER_HH
#define MIKOTO_SCRIPTING_EXECUTION_ORDER_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scripting {

    /** One row of the project's script execution order ( Unity's Script Execution Order
     * settings ): the class, by the name the Inspector shows ( a C# full type name, a Lua file's
     * stem or a C++ class name ), and its order. It replaces the class's ExecutionOrder attribute.
     */
    struct ExecutionOrderEntry {
        eastl::string mClass{};
        core::i32 mOrder{};

        auto operator==( const ExecutionOrderEntry & ) const -> bool = default;
    };

    /** The project's table, as the editor and the runtime set it from Project Settings. */
    class ExecutionOrderTable final {
    public:
        static auto Set( eastl::span<const ExecutionOrderEntry> entries ) -> void;

        /** The project's order for @p className, if the table lists it. */
        MKT_NODISCARD static auto Find( eastl::string_view className ) -> eastl::optional<core::i32>;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_EXECUTION_ORDER_HH
