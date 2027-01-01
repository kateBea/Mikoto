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


#ifndef MIKOTO_CORE_TYPE_NAME_HH
#define MIKOTO_CORE_TYPE_NAME_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::core {

    /** A type's name without "class " and namespaces: "class mikoto::graphics::RenderSystem" is RenderSystem. */
    MKT_NODISCARD auto GetShortTypeName( core::cstr name ) -> eastl::string_view;

    /** The name that memory of a service or system is listed under: "Scene" and PhysicsWorldSystem give "Scene/Physics". */
    MKT_NODISCARD auto GetMemoryOwnerName( eastl::string_view area, core::cstr typeName ) -> eastl::string;

}// namespace mikoto::core

#endif// MIKOTO_CORE_TYPE_NAME_HH
