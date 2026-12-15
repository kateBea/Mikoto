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


#ifndef MIKOTO_EDITOR_EXECUTION_ORDER_EDITOR_HH
#define MIKOTO_EDITOR_EXECUTION_ORDER_EDITOR_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Scripting/Behaviour/ExecutionOrder.hh>

#include <Application/ScriptClassCatalog.hh>

namespace mikoto::editor {

    /** The project's script execution order in Project Settings ( Unity's Script Execution
     * Order ): classes with an order each, sorted by it; the rest keep their attribute.
     */
    class ExecutionOrderEditor final {
    public:
        /** Draws @p entries, offering the behaviour classes of @p classes to add; returns the
         * edited table in the frame it changes.
         */
        MKT_NODISCARD static auto Draw( eastl::span<const scripting::ExecutionOrderEntry> entries, eastl::span<const ScriptClassEntry> classes, bool editable )
                -> eastl::optional<eastl::vector<scripting::ExecutionOrderEntry>>;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_EXECUTION_ORDER_EDITOR_HH
