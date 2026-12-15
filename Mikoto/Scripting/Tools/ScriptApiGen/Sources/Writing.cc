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

#include <unordered_map>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    // The engine's type for each arithmetic value type; Lua and the engine thunks convert ABI
    // values to these.
    static const std::unordered_map<std::string, std::string> kEngineValueTypes{
        { "Vector2", "core::float2" },
        { "Vector3", "core::float3" },
        { "Vector4", "core::float4" },
        { "Quaternion", "core::quat" },
        { "Color", "core::float4" },
    };

    auto GetEngineValueType( const std::string &type ) -> std::string {
        // Records such as RaycastHit have no engine counterpart: the engine fills the ABI struct.
        const auto found{ kEngineValueTypes.find( type ) };
        return found != kEngineValueTypes.end() ? found->second : "abi::" + type;
    }

    auto IsObject( const Schema &schema, const std::string &type ) -> bool {
        return !type.empty() && schema.Find( type ).mKind == TypeKind::eObject;
    }

    auto KindOf( const Schema &schema, const std::string &type ) -> TypeKind {
        return schema.Find( type ).mKind;
    }

    auto PrimitiveOf( const Schema &schema, const std::string &type ) -> Primitive {
        return schema.Find( type ).mPrimitive;
    }

    auto MemberName( const std::string &field ) -> std::string {
        return "m" + field;
    }

    auto EnumeratorName( const std::string &value ) -> std::string {
        return "e" + value;
    }

    // Defaults trail ( as in C# and C++ ), so each overload drops one more of them.
    auto GetOverloadCounts( const std::vector<Parameter> &parameters ) -> std::vector<std::size_t> {
        std::vector<std::size_t> counts{ parameters.size() };

        for ( auto count{ parameters.size() }; count > 0 && parameters[count - 1].mDefault; --count ) {
            counts.push_back( count - 1 );
        }

        return counts;
    }

}// namespace mikoto::scriptgen
