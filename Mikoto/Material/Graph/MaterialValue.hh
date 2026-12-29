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
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_VALUE_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_VALUE_HH

#include <EASTL/optional.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

namespace mikoto::material::graph {
    /** What a pin carries. Closure is a shading bundle ( BSDF, emission, volume ), like
     * Blender's shader socket; it only connects to closures.
     */
    enum class ValueType : core::u8 {
        eNone,
        eBool,
        eInt,
        eFloat,
        eFloat2,
        eFloat3,
        eFloat4,
        eColor, /**< Linear RGBA. */
        eTexture2D,
        eTextureCube,
        eClosure,
    };

    inline constexpr core::u32 kMaxComponents{ 4 };

    /** 1 for scalars, 2 to 4 for vectors and colors, 0 for everything else. */
    MKT_NODISCARD auto GetComponentCount( ValueType type ) -> core::u32;
    MKT_NODISCARD auto IsNumeric( ValueType type ) -> bool;
    MKT_NODISCARD auto IsTexture( ValueType type ) -> bool;

    /** The float vector type with @p components components ( 1 is Float ). */
    MKT_NODISCARD auto GetVectorType( core::u32 components ) -> ValueType;

    /** Implicit conversions on a link, as in Blender:
     * - bool widens to int and int to float;
     * - a scalar widens to any vector by repetition;
     * - a vector narrows by dropping components and widens by padding zeros ( alpha 1 for colors );
     * - Color and Float4 are interchangeable;
     * - textures and closures only connect to their own type.
     */
    MKT_NODISCARD auto CanConvert( ValueType from, ValueType to ) -> bool;

    MKT_NODISCARD auto GetTypeName( ValueType type ) -> eastl::string_view;
    MKT_NODISCARD auto ParseType( eastl::string_view name ) -> ValueType;

    /** A pin default or a constant. Numbers keep integers and booleans exact; textures
     * name their asset.
     */
    struct Value {
        ValueType mType{ ValueType::eNone };
        core::float4 mNumber{}; /**< Float components, in order. */
        core::i32 mInteger{};
        bool mBoolean{};
        filesystem::Path mTexture{};

        MKT_NODISCARD static auto Bool( bool value ) -> Value;
        MKT_NODISCARD static auto Int( core::i32 value ) -> Value;
        MKT_NODISCARD static auto Float( core::f32 value ) -> Value;
        MKT_NODISCARD static auto Vector( core::u32 components, const core::float4 &value ) -> Value;
        MKT_NODISCARD static auto Color( const core::float4 &value ) -> Value;
        MKT_NODISCARD static auto Texture( ValueType type, const filesystem::Path &path ) -> Value;

        /** The value seen through a link to @p type ( CanConvert must hold ). */
        MKT_NODISCARD auto Convert( ValueType type ) const -> Value;

        /** The numeric value as four floats ( booleans and integers converted ). */
        MKT_NODISCARD auto AsFloat4() const -> core::float4;

        MKT_NODISCARD auto operator==( const Value &other ) const -> bool = default;
    };

    MKT_NODISCARD auto WriteValue( const Value &value ) -> yaml::Node;

    /** Reads a value written by WriteValue as @p type; malformed data yields nullopt. */
    MKT_NODISCARD auto ReadValue( const yaml::Node &node, ValueType type ) -> eastl::optional<Value>;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_VALUE_HH
