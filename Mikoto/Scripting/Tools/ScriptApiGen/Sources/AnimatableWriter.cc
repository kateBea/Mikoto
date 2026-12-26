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


#include <optional>
#include <string>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    struct Animation {
        std::string mKind{};
        int mChannels{ 1 };
    };

    /** How a property of @p type moves; empty for what has no values in between, such as text or actors. */
    static auto GetAnimation( const Type &type ) -> std::optional<Animation> {
        if ( type.mKind == TypeKind::eEnum ) {
            return Animation{ .mKind = "eChoice" };
        }

        if ( type.mName == "Color" ) {
            return Animation{ .mKind = "eColor", .mChannels = 4 };
        }

        if ( type.mKind == TypeKind::eValue && type.mName.starts_with( "Vector" ) ) {
            return Animation{ .mKind = "eVector", .mChannels = static_cast<int>( type.mFields.size() ) };
        }

        switch ( type.mPrimitive ) {
            case Primitive::eF32:
            case Primitive::eF64: return Animation{ .mKind = "eNumber" };
            case Primitive::eI32:
            case Primitive::eU32: return Animation{ .mKind = "eWhole" };
            case Primitive::eBool: return Animation{ .mKind = "eSwitch" };
            default: return std::nullopt;
        }
    }

    /** The engine's name of a type a setter takes. */
    static auto GetValueType( const Type &type ) -> std::string {
        if ( type.mKind == TypeKind::eEnum ) {
            return type.mName;
        }

        switch ( type.mPrimitive ) {
            case Primitive::eF32: return "core::f32";
            case Primitive::eF64: return "core::f64";
            case Primitive::eI32: return "core::i32";
            case Primitive::eU32: return "core::u32";
            case Primitive::eBool: return "bool";
            default: return GetEngineValueType( type.mName );
        }
    }

    auto WriteAnimatableProperties( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n\n"
            << "#include <Scripting/Api/AnimatableProperties.hh>\n\n#include \"ScriptApiImplementation.g.hh\"\n\n"
            << "namespace mikoto::scripting::api {\n\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind != TypeKind::eEnum || type.mValues.empty() ) {
                continue;
            }

            out << "    [[maybe_unused]] static constexpr core::cstr k" << type.mName << "Choices[]{ ";

            for ( const auto &value: type.mValues ) {
                out << "\"" << value << "\", ";
            }

            out << "};\n";
        }

        out << "\n    static constexpr AnimatableProperty kProperties[]{\n";

        for ( const auto *owner: schema.GetComponentTypes() ) {
            // A transform has a track of its own.
            if ( owner->mName == "Transform" ) {
                continue;
            }

            for ( const auto &member: owner->mMembers ) {
                if ( member.mKind != MemberKind::eProperty || member.mReadOnly || member.mStatic ) {
                    continue;
                }

                const auto &type{ schema.Find( member.mType ) };
                const auto animation{ GetAnimation( type ) };

                if ( !animation ) {
                    continue;
                }

                out << "        {\n"
                    << "            .mName = \"" << owner->mName << "." << member.mName << "\",\n"
                    << "            .mComponent = \"" << owner->mName << "\",\n"
                    << "            .mProperty = \"" << member.mName << "\",\n"
                    << "            .mKind = AnimatableKind::" << animation->mKind << ",\n"
                    << "            .mChannels = " << animation->mChannels << ",\n";

                if ( type.mKind == TypeKind::eEnum ) {
                    out << "            .mChoices = k" << type.mName << "Choices,\n";
                }

                out << "            .mExists = []( const AnimatableProperty &, scene::Actor &actor ) -> bool { return " << owner->mName << "::Exists( actor ); },\n"
                    << "            .mRead = []( const AnimatableProperty &, scene::Actor &actor ) -> core::float4 { return ToChannels( " << owner->mName << "::Get" << member.mName << "( actor ) ); },\n"
                    << "            .mWrite = []( const AnimatableProperty &, scene::Actor &actor, const core::float4 &value ) -> void { " << owner->mName << "::Set" << member.mName
                    << "( actor, FromChannels<" << GetValueType( type ) << ">( value ) ); },\n        },\n";
            }
        }

        out << "    };\n\n"
            << "    auto GetAnimatableProperties() -> eastl::span<const AnimatableProperty> {\n        return kProperties;\n    }\n\n"
            << "}// namespace mikoto::scripting::api\n";
    }

}// namespace mikoto::scriptgen
