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

#include <Material/Graph/MaterialValue.hh>

namespace mikoto::material::graph {
    struct TypeInfo {
        ValueType mType{};
        eastl::string_view mName{};
        core::u32 mComponents{};
    };

    static constexpr eastl::array kTypes{
        TypeInfo{ ValueType::eNone, "None", 0 },
        TypeInfo{ ValueType::eBool, "Bool", 1 },
        TypeInfo{ ValueType::eInt, "Int", 1 },
        TypeInfo{ ValueType::eFloat, "Float", 1 },
        TypeInfo{ ValueType::eFloat2, "Float2", 2 },
        TypeInfo{ ValueType::eFloat3, "Float3", 3 },
        TypeInfo{ ValueType::eFloat4, "Float4", 4 },
        TypeInfo{ ValueType::eColor, "Color", 4 },
        TypeInfo{ ValueType::eTexture2D, "Texture2D", 0 },
        TypeInfo{ ValueType::eTextureCube, "TextureCube", 0 },
        TypeInfo{ ValueType::eClosure, "Closure", 0 },
    };

    static constexpr core::usize kColorAlpha{ 3 };

    MKT_NODISCARD static auto GetInfo( ValueType type ) -> const TypeInfo & {
        return kTypes[static_cast<core::usize>( type )];
    }

    auto GetComponentCount( ValueType type ) -> core::u32 {
        return GetInfo( type ).mComponents;
    }

    auto IsNumeric( ValueType type ) -> bool {
        return GetComponentCount( type ) > 0;
    }

    auto IsTexture( ValueType type ) -> bool {
        return type == ValueType::eTexture2D || type == ValueType::eTextureCube;
    }

    auto GetVectorType( core::u32 components ) -> ValueType {
        switch ( components ) {
            case 1:
                return ValueType::eFloat;
            case 2:
                return ValueType::eFloat2;
            case 3:
                return ValueType::eFloat3;
            case 4:
                return ValueType::eFloat4;
            default:
                return ValueType::eNone;
        }
    }

    auto CanConvert( ValueType from, ValueType to ) -> bool {
        if ( from == to ) {
            return from != ValueType::eNone;
        }

        if ( !IsNumeric( from ) || !IsNumeric( to ) ) {
            return false;
        }

        // Discrete types only widen: bool to int, then int to any float type.
        if ( to == ValueType::eBool ) {
            return false;
        }

        if ( to == ValueType::eInt ) {
            return from == ValueType::eBool;
        }

        return true;
    }

    auto GetTypeName( ValueType type ) -> eastl::string_view {
        return GetInfo( type ).mName;
    }

    auto ParseType( eastl::string_view name ) -> ValueType {
        for ( const auto &info: kTypes ) {
            if ( info.mName == name ) {
                return info.mType;
            }
        }

        return ValueType::eNone;
    }

    auto Value::Bool( bool value ) -> Value {
        return Value{ .mType = ValueType::eBool, .mBoolean = value };
    }

    auto Value::Int( core::i32 value ) -> Value {
        return Value{ .mType = ValueType::eInt, .mInteger = value };
    }

    auto Value::Float( core::f32 value ) -> Value {
        return Value{ .mType = ValueType::eFloat, .mNumber = { value, 0.0f, 0.0f, 0.0f } };
    }

    auto Value::Vector( core::u32 components, const core::float4 &value ) -> Value {
        Value result{ .mType = GetVectorType( components ) };

        for ( core::u32 i{}; i < components && i < kMaxComponents; ++i ) {
            result.mNumber[i] = value[i];
        }

        return result;
    }

    auto Value::Color( const core::float4 &value ) -> Value {
        return Value{ .mType = ValueType::eColor, .mNumber = value };
    }

    auto Value::Texture( ValueType type, const filesystem::Path &path ) -> Value {
        return Value{ .mType = type, .mTexture = path };
    }

    auto Value::AsFloat4() const -> core::float4 {
        switch ( mType ) {
            case ValueType::eBool:
                return core::float4{ mBoolean ? 1.0f : 0.0f };
            case ValueType::eInt:
                return core::float4{ core::as<core::f32>( mInteger ) };
            default:
                return mNumber;
        }
    }

    auto Value::Convert( ValueType type ) const -> Value {
        if ( type == mType || !CanConvert( mType, type ) ) {
            return *this;
        }

        if ( type == ValueType::eInt ) {
            return Int( mBoolean ? 1 : 0 );
        }

        const auto from{ GetComponentCount( mType ) };
        const auto to{ GetComponentCount( type ) };
        const auto source{ AsFloat4() };
        Value result{ .mType = type };

        for ( core::u32 i{}; i < to; ++i ) {
            // Scalars repeat; vectors keep their components and pad with zeros.
            result.mNumber[i] = from == 1 ? source.x : ( i < from ? source[i] : 0.0f );
        }

        if ( type == ValueType::eColor && from < GetComponentCount( ValueType::eColor ) && from != 1 ) {
            result.mNumber[kColorAlpha] = 1.0f;
        }

        return result;
    }

    auto WriteValue( const Value &value ) -> YAML::Node {
        YAML::Node node{};

        switch ( value.mType ) {
            case ValueType::eBool:
                node = value.mBoolean;
                break;
            case ValueType::eInt:
                node = value.mInteger;
                break;
            case ValueType::eTexture2D:
            case ValueType::eTextureCube:
                node = std::string{ value.mTexture.GetPath().data(), value.mTexture.GetPath().size() };
                break;
            default:
                for ( core::u32 i{}; i < GetComponentCount( value.mType ); ++i ) {
                    node.push_back( value.mNumber[i] );
                }

                node.SetStyle( YAML::EmitterStyle::Flow );
                break;
        }

        return node;
    }

    auto ReadValue( const YAML::Node &node, ValueType type ) -> eastl::optional<Value> {
        try {
            switch ( type ) {
                case ValueType::eBool:
                    return Value::Bool( node.as<bool>() );
                case ValueType::eInt:
                    return Value::Int( node.as<core::i32>() );
                case ValueType::eTexture2D:
                case ValueType::eTextureCube:
                    return Value::Texture( type, filesystem::Path{ node.as<std::string>().c_str() } );
                default: {
                    const auto components{ GetComponentCount( type ) };

                    if ( !components || !node.IsSequence() || node.size() != components ) {
                        return eastl::nullopt;
                    }

                    Value value{ .mType = type };

                    for ( core::u32 i{}; i < components; ++i ) {
                        value.mNumber[i] = node[i].as<core::f32>();
                    }

                    return value;
                }
            }
        } catch ( const YAML::Exception & ) {
            return eastl::nullopt;
        }
    }
}// namespace mikoto::material::graph
