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


#include <EASTL/array.h>

#include <Core/TypeName.hh>

namespace mikoto::core {

    // Longest first: "PhysicsWorldSystem" is Physics.
    static constexpr eastl::array<eastl::string_view, 3> kOwnerSuffixes{ "WorldSystem", "System", "Service" };

    auto GetShortTypeName( const core::cstr name ) -> eastl::string_view {
        const eastl::string_view full{ name };
        const auto separator{ full.rfind( "::" ) };
        const auto start{ separator == eastl::string_view::npos ? full.rfind( ' ' ) : separator + 1 };
        return start == eastl::string_view::npos ? full : full.substr( start + 1 );
    }

    auto GetMemoryOwnerName( const eastl::string_view area, const core::cstr typeName ) -> eastl::string {
        auto part{ GetShortTypeName( typeName ) };

        for ( const auto suffix: kOwnerSuffixes ) {
            if ( part.size() > suffix.size() && part.substr( part.size() - suffix.size() ) == suffix ) {
                part = part.substr( 0, part.size() - suffix.size() );
                break;
            }
        }

        eastl::string name{ area.data(), area.size() };
        name += '/';
        name.append( part.data(), part.size() );
        return name;
    }

}// namespace mikoto::core
