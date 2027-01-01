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

#ifndef MIKOTO_SCRIPT_API_GEN_SCHEMA_HH
#define MIKOTO_SCRIPT_API_GEN_SCHEMA_HH

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mikoto::scriptgen {

    /** What a type is ( ScriptApi.yaml's kind ). */
    enum class TypeKind {
        ePrimitive, /**< bool, i32, u32, f32, f64, string: built in */
        eValue,
        eEnum,
        eStatic,
        eObject,

        /** Something a script holds by a number and lets go of ( a GPU buffer ): "kind: resource". */
        eResource,
    };

    enum class Primitive {
        eNone,
        eBool,
        eI32,
        eU32,
        eF32,
        eF64,
        eU64, /**< only for calls the languages' own layers make: Lua's numbers are too coarse for it */
        eString,
        eBytes, /**< plain memory: C#'s spans, C++'s spans, Lua's buffer or a table of numbers */
    };

    struct Field {
        std::string mName{};
        std::string mType{};
    };

    struct Parameter {
        std::string mName{};
        std::string mType{};
        std::optional<std::string> mDefault{};

        /** Filled by the call ( a value type ): C# out, Lua's extra results, a C++ reference. */
        bool mOut{};
    };

    enum class MemberKind {
        eProperty,
        eMethod,
    };

    struct Member {
        MemberKind mKind{};
        std::string mName{};
        std::string mType{}; /**< a property's type, or a method's return ( empty for void ) */
        std::vector<Parameter> mParameters{};

        /** The method returns a list of mType ( "returns: Actor[]" ); object and value types. */
        bool mList{};
        std::string mDoc{};
        bool mReadOnly{};
        bool mStatic{};
        bool mInternal{}; /**< as a type's */
    };

    /** Something the engine calls on a script class ( Unity's Awake, Update, OnTriggerEnter ). */
    struct Message {
        std::string mName{};
        std::vector<Parameter> mParameters{}; /**< at most one; Send passes a pointer to it, for a string its characters */
        std::string mDoc{};
    };

    /** Whether every field of a value type is f32: those have arithmetic and constructors. */
    struct Type;
    [[nodiscard]] auto IsArithmetic( const Type &type ) -> bool;

    struct Type {
        std::string mName{};
        TypeKind mKind{};
        Primitive mPrimitive{};

        std::string mDoc{};

        std::vector<Field> mFields{};
        std::vector<std::string> mValues{};
        std::vector<Member> mMembers{};
        std::vector<Message> mMessages{};

        bool mComponent{};

        /**
         * An actor can hold several: the reference carries which one, and the engine
         * functions take it.
         */
        bool mInstanced{};

        /** Scripts derive from it, and the engine sends it the messages. */
        bool mInheritable{};

        /** For the languages' own layers: internal in C#, absent in Lua and the reference. */
        bool mInternal{};

        /**
         * An enum whose values the generator fills: "components" lists every component type
         * GetComponent can return ( ComponentType ).
         */
        std::string mGenerated{};
    };

    /** One C ABI entry point: a property's getter or setter, or a method. */
    struct Function {
        const Type *mOwner{};
        const Member *mMember{};
        std::string mName{}; /**< TypeGetName, TypeSetName or TypeName: unique across the API */
        bool mSetter{};

        /** The object the call acts on, if any: object members that are not static. */
        [[nodiscard]] auto HasSelf() const -> bool;

        /** Parameters as the call takes them: a setter's value, or the method's. */
        [[nodiscard]] auto GetParameters() const -> std::vector<Parameter>;

        /** The result type, empty for none. */
        [[nodiscard]] auto GetResult() const -> std::string;
    };

    class Schema {
    public:
        [[nodiscard]] auto GetHash() const -> std::uint64_t { return mHash; }
        [[nodiscard]] auto GetTypes() const -> const std::vector<Type> & { return mTypes; }
        [[nodiscard]] auto GetFunctions() const -> const std::vector<Function> & { return mFunctions; }

        /** The types scripts derive from, which carry messages. */
        [[nodiscard]] auto GetInheritableTypes() const -> std::vector<const Type *>;

        /** The engine component types GetComponent finds: components that are neither instanced
         * nor inheritable ( behaviours are found by each language's runtime ), in schema order.
         */
        [[nodiscard]] auto GetComponentTypes() const -> std::vector<const Type *>;

        /** The enum listing GetComponentTypes, when the schema declares one. */
        [[nodiscard]] auto FindComponentEnum() const -> const Type *;

        /** The named type, built-in primitives included; throws when unknown. */
        [[nodiscard]] auto Find( const std::string &name ) const -> const Type &;

        /** Loads and checks ScriptApi.yaml; throws std::runtime_error with the problem. */
        static auto Load( const std::filesystem::path &path ) -> Schema;

    private:
        // [Internal usage]
        auto Check() -> void;
        auto BuildFunctions() -> void;
        auto CheckReference( const std::string &owner, const std::string &typeName ) const -> void;

    private:
        std::vector<Type> mTypes{};
        std::vector<Type> mPrimitives{};
        std::vector<Function> mFunctions{};
        std::uint64_t mHash{};
    };

    /** Splits a default such as "0, 1, 0" into its components. */
    [[nodiscard]] auto SplitDefault( const std::string &value ) -> std::vector<std::string>;

}// namespace mikoto::scriptgen

#endif// MIKOTO_SCRIPT_API_GEN_SCHEMA_HH
