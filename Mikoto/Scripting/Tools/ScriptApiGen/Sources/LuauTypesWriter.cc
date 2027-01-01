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

#include <sstream>
#include <string_view>
#include <unordered_set>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    /** The Luau type of an API type; numbers have one type, and enums are numbers. */
    static auto LuauType( const Schema &schema, const std::string &name ) -> std::string {
        const auto &type{ schema.Find( name ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eBytes ) {
                    return "any";
                }

                return type.mPrimitive == Primitive::eBool ? "boolean" : type.mPrimitive == Primitive::eString ? "string" : "number";
            case TypeKind::eEnum: return "number";
            default: return type.mName;
        }
    }

    /** A parameter's name, unless Luau reserves the word. */
    static auto ParameterName( const std::string &name ) -> std::string {
        static const std::unordered_set<std::string> kKeywords{ "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while" };
        return kKeywords.contains( name ) ? name + "_" : name;
    }

    // One line per doc: the checker's tools show the comment above a declaration.
    static auto WriteDoc( const std::string &doc, const std::string &indent, std::ostream &out ) -> void {
        if ( !doc.empty() ) {
            out << indent << "--- " << doc << "\n";
        }
    }

    /** "( self, clip: string, seconds: number? )", without the outputs. */
    static auto Parameters( const Schema &schema, const Member &member, bool self ) -> std::string {
        std::string text{ self ? "self" : "" };

        for ( const auto &parameter: member.mParameters ) {
            if ( parameter.mOut ) {
                continue;
            }

            const auto optional{ parameter.mDefault || schema.Find( parameter.mType ).mKind == TypeKind::eObject || schema.Find( parameter.mType ).mKind == TypeKind::eResource };
            text += ( text.empty() ? "" : ", " ) + ParameterName( parameter.mName ) + ": " + LuauType( schema, parameter.mType ) + ( optional ? "?" : "" );
        }

        return "(" + text + ")";
    }

    /** The result, then the outputs: "( boolean, RaycastHit )". */
    static auto Results( const Schema &schema, const Member &member ) -> std::string {
        std::vector<std::string> results{};

        if ( !member.mType.empty() ) {
            const auto element{ LuauType( schema, member.mType ) };

            // A missing object is nil. Declared as present, or every script would have to test it.
            results.push_back( member.mList ? "{ " + element + " }" : element );
        }

        for ( const auto &parameter: member.mParameters ) {
            if ( parameter.mOut ) {
                results.push_back( LuauType( schema, parameter.mType ) );
            }
        }

        if ( results.size() == 1 ) {
            return results.front();
        }

        std::string text{};

        for ( const auto &result: results ) {
            text += ( text.empty() ? "" : ", " ) + result;
        }

        return "(" + text + ")";
    }

    static auto FunctionType( const Schema &schema, const Member &member, const std::string &self ) -> std::string {
        auto parameters{ Parameters( schema, member, false ) };

        if ( !self.empty() ) {
            parameters = "(self: " + self + ( parameters == "()" ? ")" : ", " + parameters.substr( 1 ) );
        }

        return parameters + " -> " + Results( schema, member );
    }

    // The maths types' operators and helpers ( LuaMath.cc ), which the schema does not list.
    static constexpr const char *kVectorMembers{ R"(    Magnitude: number
    SqrMagnitude: number
    Normalized: @T@
    function __add(self, other: @T@): @T@
    function __sub(self, other: @T@): @T@
    function __mul(self, other: number): @T@
    function __div(self, other: number): @T@
    function __unm(self): @T@
    function Dot(self, other: @T@): number
    function Distance(self, other: @T@): number
    function Lerp(self, other: @T@, t: number): @T@
    function LerpUnclamped(self, other: @T@, t: number): @T@
    function Scale(self, other: @T@): @T@
)" };

    static constexpr const char *kVectorFunctions{ R"(    Zero: @T@,
    One: @T@,
    Dot: (a: @T@, b: @T@) -> number,
    Distance: (a: @T@, b: @T@) -> number,
    Lerp: (a: @T@, b: @T@, t: number) -> @T@,
    LerpUnclamped: (a: @T@, b: @T@, t: number) -> @T@,
    Scale: (a: @T@, b: @T@) -> @T@,
)" };

    struct ValueExtras {
        const char *mType{};
        const char *mMembers{};
        const char *mFunctions{};
    };

    static constexpr ValueExtras kValueExtras[]{
        { "Vector2", kVectorMembers, "    Up: Vector2,\n    Right: Vector2,\n" },
        { "Vector3", kVectorMembers, R"(    Up: Vector3,
    Down: Vector3,
    Right: Vector3,
    Left: Vector3,
    Forward: Vector3,
    Back: Vector3,
    Cross: (a: Vector3, b: Vector3) -> Vector3,
    Reflect: (direction: Vector3, normal: Vector3) -> Vector3,
    Project: (vector: Vector3, normal: Vector3) -> Vector3,
    ProjectOnPlane: (vector: Vector3, normal: Vector3) -> Vector3,
    Angle: (from: Vector3, to: Vector3) -> number,
    ClampMagnitude: (vector: Vector3, maxLength: number) -> Vector3,
    MoveTowards: (current: Vector3, target: Vector3, maxDistanceDelta: number) -> Vector3,
    SmoothDamp: (current: Vector3, target: Vector3, velocity: Vector3, smoothTime: number, deltaTime: number) -> (Vector3, Vector3),
)" },
        { "Vector4", kVectorMembers, "" },
        { "Quaternion", R"(    EulerAngles: Vector3
    Normalized: Quaternion
    function __mul(self, other: any): any
)",
            R"(    Identity: Quaternion,
    Euler: (x: any, y: number?, z: number?) -> Quaternion,
    AngleAxis: (angle: number, axis: Vector3) -> Quaternion,
    LookRotation: (forward: Vector3, up: Vector3?) -> Quaternion,
    FromToRotation: (from: Vector3, to: Vector3) -> Quaternion,
    Inverse: (value: Quaternion) -> Quaternion,
    Dot: (a: Quaternion, b: Quaternion) -> number,
    Angle: (a: Quaternion, b: Quaternion) -> number,
    Slerp: (a: Quaternion, b: Quaternion, t: number) -> Quaternion,
    Lerp: (a: Quaternion, b: Quaternion, t: number) -> Quaternion,
    RotateTowards: (from: Quaternion, to: Quaternion, maxDegreesDelta: number) -> Quaternion,
)" },
        { "Color", R"(    function __add(self, other: Color): Color
    function __mul(self, other: any): Color
)",
            R"(    White: Color,
    Black: Color,
    Red: Color,
    Green: Color,
    Blue: Color,
    Clear: Color,
    Lerp: (a: Color, b: Color, t: number) -> Color,
)" },
    };

    struct StaticExtras {
        const char *mType{};
        const char *mFunctions{};
    };

    // Functions of static classes that take and give Lua's own values.
    static constexpr StaticExtras kStaticExtras[]{
        { "SaveGame", R"(    --- Saves a table ( of numbers, strings, booleans, vectors, quaternions, colors and more tables ) or one such value. False when it can't be written.
    Write: (slot: string, value: any) -> boolean,
    --- What Write saved, or nil without a save.
    Read: (slot: string) -> any,
    --- All slots with a save, the newest first.
    List: () -> { string },
)" },
        { "DataTable", R"(    --- The rows of a .csv file of the project, in their order: each a table with its cells by the names in the first row. Empty cells are nil. With a column, such as "Name", the rows by what they have there.
    Read: (path: string, column: string?) -> { [any]: any },
)" },
    };

    // What the runtime adds besides the schema ( LuaBehaviourRuntime.cc, LuaMath.cc ).
    static constexpr const char *kRuntimeTypes{ R"(
--- What a coroutine yields to wait, and what StartCoroutine returns.
export type Wait = any

declare function WaitForSeconds(seconds: number): Wait
declare function WaitForSecondsRealtime(seconds: number): Wait
declare function WaitForFixedUpdate(): Wait
declare function WaitForEndOfFrame(): Wait
declare function WaitUntil(condition: () -> boolean): Wait
declare function WaitWhile(condition: () -> boolean): Wait

declare ScriptableAsset: { Load: (path: string) -> any }

--- A table every script of the world shares.
declare Shared: { [any]: any }

declare Mathf: {
    PI: number,
    Deg2Rad: number,
    Rad2Deg: number,
    Epsilon: number,
    Clamp: (value: number, min: number, max: number) -> number,
    Clamp01: (value: number) -> number,
    Lerp: (a: number, b: number, t: number) -> number,
    LerpUnclamped: (a: number, b: number, t: number) -> number,
    InverseLerp: (a: number, b: number, value: number) -> number,
    SmoothStep: (from: number, to: number, t: number) -> number,
    MoveTowards: (current: number, target: number, maxDelta: number) -> number,
    SmoothDamp: (current: number, target: number, velocity: number, smoothTime: number, deltaTime: number) -> (number, number),
    Repeat: (value: number, length: number) -> number,
    PingPong: (value: number, length: number) -> number,
    DeltaAngle: (current: number, target: number) -> number,
    Sign: (value: number) -> number,
}
)" };

    static auto Replace( std::string text, const std::string &type ) -> std::string {
        static constexpr std::string_view kPlaceholder{ "@T@" };

        for ( auto at{ text.find( kPlaceholder ) }; at != std::string::npos; at = text.find( kPlaceholder, at + type.size() ) ) {
            text.replace( at, kPlaceholder.size(), type );
        }

        return text;
    }

    static auto WriteValue( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        const ValueExtras *extras{};

        for ( const auto &candidate: kValueExtras ) {
            extras = candidate.mType == type.mName ? &candidate : extras;
        }

        WriteDoc( type.mDoc, "", out );
        out << "declare extern type " << type.mName << " with\n";

        for ( const auto &field: type.mFields ) {
            const auto object{ schema.Find( field.mType ).mKind == TypeKind::eObject };
            // Vector3 is Luau's vector, which cannot be changed in place.
            out << "    " << ( type.mName == "Vector3" ? "read " : "" ) << field.mName << ": " << LuauType( schema, field.mType ) << ( object ? "?" : "" ) << "\n";
        }

        out << ( extras ? Replace( extras->mMembers, type.mName ) : std::string{} ) << "end\n\n";

        // The global: callable, with the functions and constants.
        std::string constructor{};

        for ( const auto &field: IsArithmetic( type ) ? type.mFields : std::vector<Field>{} ) {
            constructor += ( constructor.empty() ? "" : ", " ) + field.mName + ": number?";
        }

        const auto vector{ extras && extras->mMembers == kVectorMembers };
        out << "declare " << type.mName << ": ((" << constructor << ") -> " << type.mName << ") & {\n"
            << ( vector ? Replace( kVectorFunctions, type.mName ) : std::string{} ) << ( extras ? extras->mFunctions : "" ) << "}\n\n";
    }

    static auto WriteObject( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        // Behaviours are tables a script adds its own fields to, so their type is one too.
        const auto table{ type.mInheritable };
        const auto end{ table ? ",\n" : "\n" };

        WriteDoc( type.mDoc, "", out );
        out << ( table ? "export type " + type.mName + " = {\n" : "declare extern type " + type.mName + " with\n" );

        if ( type.mComponent ) {
            out << "    Actor: Actor" << end;

            if ( type.mName != "Transform" ) {
                out << "    Transform: Transform" << end;
            }
        }

        const auto writeMethod{ [&]( const Member &member ) {
            if ( table ) {
                out << "    " << member.mName << ": " << FunctionType( schema, member, "any" ) << end;
            }
            else {
                out << "    function " << member.mName << Parameters( schema, member, true ) << ": " << Results( schema, member ) << end;
            }
        } };

        for ( const auto &member: type.mMembers ) {
            if ( member.mStatic || member.mInternal ) {
                continue;
            }

            WriteDoc( member.mDoc, "    ", out );

            if ( member.mKind == MemberKind::eProperty ) {
                out << "    " << member.mName << ": " << LuauType( schema, member.mType ) << end;
            }
            else {
                writeMethod( member );
            }
        }

        if ( table ) {
            out << "    StartCoroutine: (self: any, routine: (...any) -> ...any, ...any) -> Wait,\n"
                << "    StopCoroutine: (self: any, routine: Wait) -> (),\n    StopAllCoroutines: (self: any) -> (),\n"
                << "    --- Runs one of the class's ServerCalls on the server; at once on the server itself.\n    CallServer: (self: any, method: string, ...any) -> (),\n"
                << "    --- Runs one of the class's ClientCalls for every player who has this actor. Only the server can.\n    CallClients: (self: any, method: string, ...any) -> (),\n"
                << "    --- The same, for one player.\n    CallPlayer: (self: any, player: number, method: string, ...any) -> (),\n}\n\n";
            return;
        }

        if ( type.mName == "Actor" ) {
            out << "    --- The Lua behaviour of that script: its file name without the extension.\n    function GetBehaviour(self, name: string): any\n"
                << "    function GetComponent(self, name: string): any\n    function AddComponent(self, name: string): any\n    function RemoveComponent(self, name: string): boolean\n";
        }

        out << "end\n\n";
        bool declared{};

        for ( const auto &member: type.mMembers ) {
            if ( member.mStatic && !member.mInternal && member.mKind == MemberKind::eMethod ) {
                out << ( declared ? "" : "declare " + type.mName + ": {\n" );
                declared = true;
                WriteDoc( member.mDoc, "    ", out );
                out << "    " << member.mName << ": " << FunctionType( schema, member, "" ) << ",\n";
            }
        }

        out << ( declared ? "}\n\n" : "" );
    }

    auto WriteLuauTypes( const Schema &schema, std::ostream &out ) -> void {
        out << "-- " << kGeneratedNotice << "\n"
            << "-- Mikoto's scripting API for Luau's type checker: point luau-lsp's definition files at it.\n\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mInternal ) {
                continue;
            }

            switch ( type.mKind ) {
                case TypeKind::eValue: WriteValue( schema, type, out ); break;
                case TypeKind::eResource:
                case TypeKind::eObject: WriteObject( schema, type, out ); break;
                case TypeKind::eEnum:
                    WriteDoc( type.mDoc, "", out );
                    out << "declare " << type.mName << ": {\n";

                    for ( const auto &value: type.mValues ) {
                        out << "    " << value << ": number,\n";
                    }

                    out << "}\n\n";
                    break;
                case TypeKind::eStatic:
                    WriteDoc( type.mDoc, "", out );
                    out << "declare " << type.mName << ": {\n";

                    for ( const auto &member: type.mMembers ) {
                        if ( member.mInternal ) {
                            continue;
                        }

                        const auto property{ member.mKind == MemberKind::eProperty };
                        WriteDoc( member.mDoc, "    ", out );
                        out << "    " << member.mName << ": " << ( property ? LuauType( schema, member.mType ) : FunctionType( schema, member, "" ) ) << ",\n";
                    }

                    for ( const auto &extras: kStaticExtras ) {
                        out << ( extras.mType == type.mName ? extras.mFunctions : "" );
                    }

                    out << "}\n\n";
                    break;
                default: break;
            }
        }

        out << kRuntimeTypes;
    }

    // The same text inside the engine, for the editor's own checks. MSVC limits one literal's length.
    auto WriteLuauTypesSource( const Schema &schema, std::ostream &out ) -> void {
        static constexpr std::size_t kPieceLength{ 8000 };
        std::ostringstream text{};
        WriteLuauTypes( schema, text );
        const auto types{ text.str() };

        out << "// " << kGeneratedNotice << "\n\n#include <string>\n\n#include <Scripting/Api/LuaScriptApi.hh>\n\nnamespace mikoto::scripting::api {\n\n    auto GetLuaTypeDefinitions() -> const char * {\n"
            << "        static const std::string kTypes{ [] {\n            std::string text{};\n";

        for ( std::size_t at{}; at < types.size(); at += kPieceLength ) {
            out << "            text += R\"luau(" << types.substr( at, kPieceLength ) << ")luau\";\n";
        }

        out << "            return text;\n        }() };\n\n        return kTypes.c_str();\n    }\n\n}// namespace mikoto::scripting::api\n";
    }

}// namespace mikoto::scriptgen
