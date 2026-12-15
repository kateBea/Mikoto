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
#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <Core/Profiler.hh>

#include <Material/Graph/MaterialIR.hh>

namespace mikoto::material::graph {
    // How an operation's arguments and result are typed.
    enum class Signature : core::u8 {
        eLeaf,
        eComponentWise,// Numeric arguments of width 1 or the result's width.
        eSelect,// A scalar condition, then two component-wise arguments.
        eFixed,// mArguments and mResult below.
        eSpecial,// Typed in InferType.
    };

    struct OpInfo {
        IROp mOp{};
        eastl::string_view mName{};
        Signature mSignature{};
        core::u32 mArity{};
        eastl::array<ValueType, kMaxIRArguments> mArguments{};
        ValueType mResult{};
    };

    using T = ValueType;

    static constexpr eastl::array<OpInfo, static_cast<core::usize>( IROp::eCount )> kOps{ {
        { IROp::eConstant, "Constant", Signature::eLeaf },
        { IROp::eInput, "Input", Signature::eLeaf },
        { IROp::eParameter, "Parameter", Signature::eLeaf },
        { IROp::eTexture, "Texture", Signature::eLeaf },
        { IROp::eAdd, "Add", Signature::eComponentWise, 2 },
        { IROp::eSubtract, "Subtract", Signature::eComponentWise, 2 },
        { IROp::eMultiply, "Multiply", Signature::eComponentWise, 2 },
        { IROp::eDivide, "Divide", Signature::eComponentWise, 2 },
        { IROp::ePower, "Power", Signature::eComponentWise, 2 },
        { IROp::eMinimum, "Minimum", Signature::eComponentWise, 2 },
        { IROp::eMaximum, "Maximum", Signature::eComponentWise, 2 },
        { IROp::eAbsolute, "Absolute", Signature::eComponentWise, 1 },
        { IROp::eFloor, "Floor", Signature::eComponentWise, 1 },
        { IROp::eFraction, "Fraction", Signature::eComponentWise, 1 },
        { IROp::eSaturate, "Saturate", Signature::eComponentWise, 1 },
        { IROp::eOneMinus, "OneMinus", Signature::eComponentWise, 1 },
        { IROp::eSine, "Sine", Signature::eComponentWise, 1 },
        { IROp::eCosine, "Cosine", Signature::eComponentWise, 1 },
        { IROp::eClamp, "Clamp", Signature::eComponentWise, 3 },
        { IROp::eLerp, "Lerp", Signature::eComponentWise, 3 },
        { IROp::eStep, "Step", Signature::eComponentWise, 2 },
        { IROp::eSmoothStep, "SmoothStep", Signature::eComponentWise, 3 },
        { IROp::eSelect, "Select", Signature::eSelect, 3 },
        { IROp::eDot, "Dot", Signature::eSpecial, 2 },
        { IROp::eCross, "Cross", Signature::eFixed, 2, { T::eFloat3, T::eFloat3 }, T::eFloat3 },
        { IROp::eNormalize, "Normalize", Signature::eSpecial, 1 },
        { IROp::eLength, "Length", Signature::eSpecial, 1 },
        { IROp::eComponent, "Component", Signature::eSpecial, 1 },
        { IROp::eAppend, "Append", Signature::eSpecial, 0 },
        { IROp::eSwizzle, "Swizzle", Signature::eSpecial, 1 },
        { IROp::eConvert, "Convert", Signature::eSpecial, 1 },
        { IROp::eTransform, "Transform", Signature::eFixed, 1, { T::eFloat3 }, T::eFloat3 },
        { IROp::eHsvToRgb, "HsvToRgb", Signature::eFixed, 1, { T::eFloat3 }, T::eFloat3 },
        { IROp::eRgbToHsv, "RgbToHsv", Signature::eFixed, 1, { T::eFloat3 }, T::eFloat3 },
        { IROp::eSample2D, "Sample2D", Signature::eFixed, 2, { T::eTexture2D, T::eFloat2 }, T::eColor },
        { IROp::eSampleCube, "SampleCube", Signature::eFixed, 2, { T::eTextureCube, T::eFloat3 }, T::eColor },
        { IROp::eNormalMap, "NormalMap", Signature::eFixed, 2, { T::eFloat3, T::eFloat }, T::eFloat3 },
        { IROp::eNoise, "Noise", Signature::eFixed, 2, { T::eFloat3, T::eFloat }, T::eFloat },
        { IROp::eVoronoi, "Voronoi", Signature::eFixed, 2, { T::eFloat3, T::eFloat }, T::eFloat },
        { IROp::eMaterialXNoise, "MaterialXNoise", Signature::eSpecial, 1 },
        { IROp::eMaterialXFractal, "MaterialXFractal", Signature::eSpecial, 3 },
        { IROp::eMaterialXCellNoise, "MaterialXCellNoise", Signature::eSpecial, 1 },
        { IROp::eMaterialXWorley, "MaterialXWorley", Signature::eSpecial, 2 },
        { IROp::ePrincipled, "Principled", Signature::eFixed, 4, { T::eColor, T::eFloat, T::eFloat, T::eFloat3 }, T::eClosure },
        { IROp::eEmission, "Emission", Signature::eFixed, 2, { T::eColor, T::eFloat }, T::eClosure },
        { IROp::eVolume, "Volume", Signature::eFixed, 2, { T::eColor, T::eFloat }, T::eClosure },
        { IROp::eMixClosure, "MixClosure", Signature::eFixed, 3, { T::eClosure, T::eClosure, T::eFloat }, T::eClosure },
        { IROp::eAddClosure, "AddClosure", Signature::eFixed, 2, { T::eClosure, T::eClosure }, T::eClosure },
    } };

    // Swizzle immediates: the component count above the four 2-bit indices.
    static constexpr core::u32 kSwizzleCountShift{ 8 };
    static constexpr core::u32 kSwizzleIndexBits{ 2 };
    static constexpr core::u32 kSwizzleIndexMask{ 3 };

    // MaterialX's colour conversions, as stdlib's mx_hsv.glsl ports them from OSL ( Foley and van
    // Dam ): hue in turns, saturation and value; HDR values pass through. The shaders' copies are in
    // MaterialGraph_Helpers.slang. https://github.com/AcademySoftwareFoundation/MaterialX/blob/main/libraries/stdlib/genglsl/lib/mx_hsv.glsl
    static constexpr core::f32 kHueSectors{ 6.0f };
    static constexpr core::f32 kMinSaturation{ 0.0001f };

    MKT_NODISCARD static auto HsvToRgb( const core::float3 &hsv ) -> core::float3 {
        const auto h{ hsv.x };
        const auto s{ hsv.y };
        const auto v{ hsv.z };

        if ( s < kMinSaturation ) {
            return core::float3{ v };
        }

        const auto sector{ kHueSectors * ( h - glm::floor( h ) ) };
        const auto index{ static_cast<core::i32>( sector ) };
        const auto f{ sector - static_cast<core::f32>( index ) };
        const auto p{ v * ( 1.0f - s ) };
        const auto q{ v * ( 1.0f - s * f ) };
        const auto t{ v * ( 1.0f - s * ( 1.0f - f ) ) };

        switch ( index ) {
            case 0: return { v, t, p };
            case 1: return { q, v, p };
            case 2: return { p, v, t };
            case 3: return { p, q, v };
            case 4: return { t, p, v };
            default: return { v, p, q };
        }
    }

    MKT_NODISCARD static auto RgbToHsv( const core::float3 &rgb ) -> core::float3 {
        const auto minimum{ glm::min( rgb.x, glm::min( rgb.y, rgb.z ) ) };
        const auto maximum{ glm::max( rgb.x, glm::max( rgb.y, rgb.z ) ) };
        const auto chroma{ maximum - minimum };
        const auto saturation{ maximum > 0.0f ? chroma / maximum : 0.0f };

        if ( saturation <= 0.0f ) {
            return { 0.0f, saturation, maximum };
        }

        core::f32 hue{};

        if ( rgb.x >= maximum ) {
            hue = ( rgb.y - rgb.z ) / chroma;
        }
        else if ( rgb.y >= maximum ) {
            hue = 2.0f + ( rgb.z - rgb.x ) / chroma;
        }
        else {
            hue = 4.0f + ( rgb.x - rgb.y ) / chroma;
        }

        hue /= kHueSectors;
        return { hue < 0.0f ? hue + 1.0f : hue, saturation, maximum };
    }

    MKT_NODISCARD static auto GetInfo( IROp op ) -> const OpInfo & {
        return kOps[static_cast<core::usize>( op )];
    }

    auto GetOpName( IROp op ) -> eastl::string_view {
        return GetInfo( op ).mName;
    }

    auto IRInstruction::operator==( const IRInstruction &other ) const -> bool {
        return mOp == other.mOp && mType == other.mType && mArguments == other.mArguments && mExtra == other.mExtra &&
               mImmediate == other.mImmediate && mConstant == other.mConstant;
    }

    auto MaterialIR::FindOutput( eastl::string_view name ) const -> IRValue {
        const auto found{ eastl::find_if( mOutputs.begin(), mOutputs.end(), [name]( const IROutput &output ) {
            return output.mName == name;
        } ) };

        return found != mOutputs.end() ? found->mValue : kInvalidIRValue;
    }

    auto MaterialIR::IsConstant( IRValue value ) const -> bool {
        return value < mInstructions.size() && mInstructions[value].mOp == IROp::eConstant;
    }

    auto IRBuilder::GetType( IRValue value ) const -> ValueType {
        return value < mIR.mInstructions.size() ? mIR.mInstructions[value].mType : ValueType::eNone;
    }

    auto IRBuilder::Error( eastl::string_view message ) -> void {
        mDiagnostics.push_back( { mSource, eastl::string{ message } } );
    }

    auto IRBuilder::Push( IRInstruction instruction ) -> IRValue {
        instruction.mSource = mSource;

        if ( const auto folded{ Fold( instruction ) } ) {
            instruction = IRInstruction{ .mOp = IROp::eConstant, .mType = folded->mType, .mConstant = *folded, .mSource = mSource };
        }

        // Equal instructions compute equal values: reuse the first.
        std::string key{};
        key.append( reinterpret_cast<const char *>( &instruction.mOp ), sizeof( instruction.mOp ) );
        key.append( reinterpret_cast<const char *>( &instruction.mType ), sizeof( instruction.mType ) );
        key.append( reinterpret_cast<const char *>( &instruction.mImmediate ), sizeof( instruction.mImmediate ) );

        for ( const auto argument: instruction.mArguments ) {
            key.append( reinterpret_cast<const char *>( &argument ), sizeof( argument ) );
        }

        key.push_back( '|' );

        for ( const auto argument: instruction.mExtra ) {
            key.append( reinterpret_cast<const char *>( &argument ), sizeof( argument ) );
        }

        if ( instruction.mOp == IROp::eConstant ) {
            const auto numbers{ instruction.mConstant.AsFloat4() };
            key.append( reinterpret_cast<const char *>( &numbers ), sizeof( numbers ) );
            key.append( instruction.mConstant.mTexture.GetPath().data(), instruction.mConstant.mTexture.GetPath().size() );
        }

        if ( const auto known{ mKnown.find( key ) }; known != mKnown.end() ) {
            return known->second;
        }

        const auto value{ core::as<IRValue>( mIR.mInstructions.size() ) };
        mIR.mInstructions.push_back( eastl::move( instruction ) );
        mKnown.emplace( eastl::move( key ), value );
        return value;
    }

    auto IRBuilder::Constant( const Value &value ) -> IRValue {
        return Push( IRInstruction{ .mOp = IROp::eConstant, .mType = value.mType, .mConstant = value } );
    }

    auto IRBuilder::Input( MaterialInput input ) -> IRValue {
        static constexpr eastl::array<ValueType, static_cast<core::usize>( MaterialInput::eCount )> kInputTypes{
            T::eFloat2, T::eFloat2, T::eFloat3, T::eFloat3, T::eFloat3, T::eColor, T::eFloat3, T::eFloat,
            T::eFloat2, T::eColor, T::eFloat, T::eFloat3, T::eColor, T::eFloat, T::eFloat, T::eFloat,
            T::eFloat3, T::eFloat3,
        };

        return Push( IRInstruction{
            .mOp = IROp::eInput,
            .mType = kInputTypes[static_cast<core::usize>( input )],
            .mImmediate = static_cast<core::u32>( input ),
        } );
    }

    auto IRBuilder::AddParameter( const IRParameter &parameter ) -> eastl::optional<core::u32> {
        auto &parameters{ mIR.mParameters };
        const auto found{ eastl::find_if( parameters.begin(), parameters.end(), [&]( const IRParameter &existing ) {
            return existing.mName == parameter.mName && existing.mCollection == parameter.mCollection;
        } ) };

        if ( found == parameters.end() ) {
            parameters.push_back( parameter );
            parameters.back().mTextureSlot = kNoTextureSlot;
            return core::as<core::u32>( parameters.size() - 1 );
        }

        if ( found->mDefault.mType != parameter.mDefault.mType ) {
            Error( "A parameter of this name already has another type." );
            return eastl::nullopt;
        }

        return core::as<core::u32>( found - parameters.begin() );
    }

    auto IRBuilder::IsParameterTexture( core::u32 slot ) const -> bool {
        return eastl::any_of( mIR.mParameters.begin(), mIR.mParameters.end(), [slot]( const IRParameter &parameter ) {
            return parameter.mTextureSlot == slot;
        } );
    }

    auto IRBuilder::Parameter( const IRParameter &parameter ) -> IRValue {
        const auto index{ AddParameter( parameter ) };

        if ( !index ) {
            return kInvalidIRValue;
        }

        return Push( IRInstruction{
            .mOp = IROp::eParameter,
            .mType = mIR.mParameters[*index].mDefault.mType,
            .mImmediate = *index,
        } );
    }

    auto IRBuilder::Texture( const Value &texture ) -> IRValue {
        auto &textures{ mIR.mTextures };
        core::u32 slot{};

        // Constant textures share a slot per path; parameter slots stay their own.
        while ( slot < textures.size() && ( textures[slot] != texture.mTexture || IsParameterTexture( slot ) ) ) {
            ++slot;
        }

        if ( slot == textures.size() ) {
            textures.push_back( texture.mTexture );
        }

        return Push( IRInstruction{
            .mOp = IROp::eTexture,
            .mType = texture.mType,
            .mImmediate = slot,
        } );
    }

    auto IRBuilder::TextureParameter( const IRParameter &parameter ) -> IRValue {
        const auto index{ AddParameter( parameter ) };

        if ( !index ) {
            return kInvalidIRValue;
        }

        auto &entry{ mIR.mParameters[*index] };

        if ( entry.mTextureSlot == kNoTextureSlot ) {
            entry.mTextureSlot = core::as<core::u32>( mIR.mTextures.size() );
            mIR.mTextures.push_back( entry.mDefault.mTexture );
        }

        return Push( IRInstruction{
            .mOp = IROp::eTexture,
            .mType = entry.mDefault.mType,
            .mImmediate = entry.mTextureSlot,
        } );
    }

    auto IRBuilder::Convert( IRValue value, ValueType type ) -> IRValue {
        const auto from{ GetType( value ) };

        if ( value == kInvalidIRValue || from == type ) {
            return value;
        }

        if ( !CanConvert( from, type ) ) {
            Error( eastl::string{ "Cannot connect " } + eastl::string{ GetTypeName( from ) } + " to " + eastl::string{ GetTypeName( type ) } + "." );
            return kInvalidIRValue;
        }

        return Push( IRInstruction{ .mOp = IROp::eConvert, .mType = type, .mArguments = { value }, .mImmediate = static_cast<core::u32>( type ) } );
    }

    auto IRBuilder::Swizzle( IRValue value, eastl::string_view components ) -> IRValue {
        static constexpr eastl::string_view kNames{ "xyzw" };
        static constexpr eastl::string_view kColorNames{ "rgba" };

        if ( components.empty() || components.size() > kMaxComponents ) {
            Error( "A swizzle takes one to four components." );
            return kInvalidIRValue;
        }

        core::u32 immediate{ core::as<core::u32>( components.size() ) << kSwizzleCountShift };

        for ( core::usize i{}; i < components.size(); ++i ) {
            auto index{ kNames.find( components[i] ) };

            if ( index == eastl::string_view::npos ) {
                index = kColorNames.find( components[i] );
            }

            if ( index == eastl::string_view::npos ) {
                Error( "Swizzle components are x, y, z, w or r, g, b, a." );
                return kInvalidIRValue;
            }

            immediate |= core::as<core::u32>( index ) << ( i * kSwizzleIndexBits );
        }

        const eastl::array arguments{ value };
        return Emit( IROp::eSwizzle, arguments, immediate );
    }

    auto IRBuilder::InferType( IROp op, eastl::span<IRValue> arguments, core::u32 immediate ) -> ValueType {
        const auto &info{ GetInfo( op ) };

        if ( op != IROp::eAppend && arguments.size() != info.mArity ) {
            Error( eastl::string{ GetOpName( op ) } + " has the wrong number of inputs." );
            return ValueType::eNone;
        }

        for ( const auto argument: arguments ) {
            if ( argument == kInvalidIRValue ) {
                return ValueType::eNone;// The argument's own error was reported.
            }
        }

        const auto width{ [this]( IRValue value ) {
            return GetComponentCount( GetType( value ) );
        } };

        switch ( info.mSignature ) {
            case Signature::eLeaf:
                return ValueType::eNone;

            case Signature::eFixed:
                for ( core::usize i{}; i < arguments.size(); ++i ) {
                    arguments[i] = Convert( arguments[i], info.mArguments[i] );

                    if ( arguments[i] == kInvalidIRValue ) {
                        return ValueType::eNone;
                    }
                }

                return info.mResult;

            case Signature::eComponentWise:
            case Signature::eSelect: {
                const core::usize first{ info.mSignature == Signature::eSelect ? 1u : 0u };
                core::u32 result{ 1 };
                bool color{};

                if ( first && width( arguments[0] ) != 1 ) {
                    Error( "A select condition is a scalar." );
                    return ValueType::eNone;
                }

                for ( core::usize i{ first }; i < arguments.size(); ++i ) {
                    if ( !IsNumeric( GetType( arguments[i] ) ) ) {
                        Error( eastl::string{ GetOpName( op ) } + " takes numbers." );
                        return ValueType::eNone;
                    }

                    result = eastl::max( result, width( arguments[i] ) );
                    color |= GetType( arguments[i] ) == ValueType::eColor;
                }

                for ( core::usize i{ first }; i < arguments.size(); ++i ) {
                    if ( width( arguments[i] ) != 1 && width( arguments[i] ) != result ) {
                        Error( eastl::string{ GetOpName( op ) } + " mixes vectors of different sizes; split or append them first." );
                        return ValueType::eNone;
                    }
                }

                return color && result == kMaxComponents ? ValueType::eColor : GetVectorType( result );
            }

            case Signature::eSpecial:
                break;
        }

        switch ( op ) {
            case IROp::eDot:
                if ( width( arguments[0] ) == 0 || width( arguments[0] ) != width( arguments[1] ) ) {
                    Error( "Dot takes two vectors of the same size." );
                    return ValueType::eNone;
                }

                return ValueType::eFloat;

            case IROp::eNormalize:
                return width( arguments[0] ) ? GetVectorType( width( arguments[0] ) ) : ValueType::eNone;

            case IROp::eLength:
                return width( arguments[0] ) ? ValueType::eFloat : ValueType::eNone;

            case IROp::eComponent:
                if ( immediate >= width( arguments[0] ) ) {
                    Error( "The component is outside the vector." );
                    return ValueType::eNone;
                }

                return ValueType::eFloat;

            case IROp::eAppend: {
                core::u32 total{};

                for ( const auto argument: arguments ) {
                    total += width( argument );
                }

                if ( arguments.empty() || total > kMaxComponents ) {
                    Error( "Append makes vectors of up to four components." );
                    return ValueType::eNone;
                }

                return GetVectorType( total );
            }

            case IROp::eSwizzle: {
                const auto count{ immediate >> kSwizzleCountShift };

                for ( core::u32 i{}; i < count; ++i ) {
                    if ( ( ( immediate >> ( i * kSwizzleIndexBits ) ) & kSwizzleIndexMask ) >= width( arguments[0] ) ) {
                        Error( "The swizzle reads a component the vector does not have." );
                        return ValueType::eNone;
                    }
                }

                return GetVectorType( count );
            }

            case IROp::eConvert:
                return static_cast<ValueType>( immediate );

            // A position, then scalars; the immediate gives the result's width.
            case IROp::eMaterialXNoise:
            case IROp::eMaterialXFractal:
            case IROp::eMaterialXCellNoise:
            case IROp::eMaterialXWorley: {
                for ( core::usize i{}; i < arguments.size(); ++i ) {
                    arguments[i] = Convert( arguments[i], i == 0 ? ValueType::eFloat3 : ValueType::eFloat );

                    if ( arguments[i] == kInvalidIRValue ) {
                        return ValueType::eNone;
                    }
                }

                const auto components{ ( immediate >> kMaterialXNoiseWidthShift ) & kMaterialXNoiseWidthMask };
                const auto dimensions{ immediate & kMaterialXNoiseDimensionMask };

                if ( components == 0 || components > kMaterialXNoiseMaxWidth || ( dimensions != 2 && dimensions != 3 ) ) {
                    Error( "MaterialX noise takes 2 or 3 dimensions and gives 1 to 3 components." );
                    return ValueType::eNone;
                }

                return GetVectorType( components );
            }

            default:
                return ValueType::eNone;
        }
    }

    auto IRBuilder::Emit( IROp op, eastl::span<const IRValue> arguments, core::u32 immediate ) -> IRValue {
        eastl::fixed_vector<IRValue, kMaxIRArguments, false> typed{ arguments.begin(), arguments.end() };
        const auto type{ InferType( op, { typed.data(), typed.size() }, immediate ) };

        if ( type == ValueType::eNone ) {
            return kInvalidIRValue;
        }

        return Push( IRInstruction{ .mOp = op, .mType = type, .mArguments = typed, .mImmediate = immediate } );
    }

    auto IRBuilder::Copy( const MaterialIR &source, const IRInstruction &instruction, eastl::span<const IRValue> arguments ) -> IRValue {
        SetSource( instruction.mSource );

        switch ( instruction.mOp ) {
            case IROp::eConstant:
                return Constant( instruction.mConstant );
            case IROp::eInput:
                return Input( static_cast<MaterialInput>( instruction.mImmediate ) );
            case IROp::eParameter:
                return Parameter( source.mParameters[instruction.mImmediate] );
            case IROp::eTexture: {
                const auto parameter{ eastl::find_if( source.mParameters.begin(), source.mParameters.end(), [&]( const IRParameter &entry ) {
                    return entry.mTextureSlot == instruction.mImmediate;
                } ) };

                if ( parameter != source.mParameters.end() ) {
                    return TextureParameter( *parameter );
                }

                return Texture( Value::Texture( instruction.mType, source.mTextures[instruction.mImmediate] ) );
            }
            case IROp::eConvert:
                return Convert( arguments[0], instruction.mType );
            default:
                return Emit( instruction.mOp, arguments, instruction.mImmediate );
        }
    }

    auto IRBuilder::AttachExtra( IRValue closure, eastl::span<const IRValue> extra ) -> void {
        if ( closure >= mIR.mInstructions.size() ) {
            return;
        }

        auto &instruction{ mIR.mInstructions[closure] };
        instruction.mExtra.assign( extra.begin(), extra.end() );
    }

    auto IRBuilder::AddOutput( eastl::string_view name, IRValue value ) -> void {
        mIR.mOutputs.push_back( { eastl::string{ name }, value } );
    }

    auto IRBuilder::Fold( const IRInstruction &instruction ) const -> eastl::optional<Value> {
        const auto &info{ GetInfo( instruction.mOp ) };
        const bool foldable{ info.mSignature == Signature::eComponentWise || info.mSignature == Signature::eSelect ||
                             instruction.mOp == IROp::eDot || instruction.mOp == IROp::eLength || instruction.mOp == IROp::eNormalize ||
                             instruction.mOp == IROp::eComponent || instruction.mOp == IROp::eAppend ||
                             instruction.mOp == IROp::eSwizzle || instruction.mOp == IROp::eConvert };

        if ( !foldable || !IsNumeric( instruction.mType ) || instruction.mArguments.empty() ) {
            return eastl::nullopt;
        }

        eastl::fixed_vector<core::float4, kMaxIRArguments, false> values{};
        eastl::fixed_vector<core::u32, kMaxIRArguments, false> widths{};

        for ( const auto argument: instruction.mArguments ) {
            const auto &source{ mIR.mInstructions[argument] };

            if ( source.mOp != IROp::eConstant ) {
                return eastl::nullopt;
            }

            values.push_back( source.mConstant.AsFloat4() );
            widths.push_back( GetComponentCount( source.mType ) );
        }

        // Scalars broadcast across the result's components.
        for ( core::usize i{}; i < values.size(); ++i ) {
            if ( widths[i] == 1 ) {
                values[i] = core::float4{ values[i].x };
            }
        }

        const auto a{ values[0] };
        const auto b{ values.size() > 1 ? values[1] : core::float4{} };
        const auto c{ values.size() > 2 ? values[2] : core::float4{} };
        core::float4 result{};

        switch ( instruction.mOp ) {
            case IROp::eAdd: result = a + b; break;
            case IROp::eSubtract: result = a - b; break;
            case IROp::eMultiply: result = a * b; break;
            case IROp::eDivide: result = a / b; break;
            case IROp::ePower: result = glm::pow( a, b ); break;
            case IROp::eMinimum: result = glm::min( a, b ); break;
            case IROp::eMaximum: result = glm::max( a, b ); break;
            case IROp::eAbsolute: result = glm::abs( a ); break;
            case IROp::eFloor: result = glm::floor( a ); break;
            case IROp::eFraction: result = glm::fract( a ); break;
            case IROp::eSaturate: result = glm::clamp( a, 0.0f, 1.0f ); break;
            case IROp::eOneMinus: result = 1.0f - a; break;
            case IROp::eSine: result = glm::sin( a ); break;
            case IROp::eCosine: result = glm::cos( a ); break;
            case IROp::eClamp: result = glm::clamp( a, b, c ); break;
            case IROp::eLerp: result = glm::mix( a, b, c ); break;
            case IROp::eStep: result = glm::step( a, b ); break;
            case IROp::eSmoothStep: result = glm::smoothstep( a, b, c ); break;
            case IROp::eSelect: result = values[0].x > 0.5f ? b : c; break;
            case IROp::eDot: {
                core::f32 sum{};

                for ( core::u32 i{}; i < widths[0]; ++i ) {
                    sum += a[i] * b[i];
                }

                result = core::float4{ sum };
                break;
            }
            case IROp::eLength:
            case IROp::eNormalize: {
                core::f32 sum{};

                for ( core::u32 i{}; i < widths[0]; ++i ) {
                    sum += a[i] * a[i];
                }

                const auto length{ std::sqrt( sum ) };
                result = instruction.mOp == IROp::eLength ? core::float4{ length } : ( length > 0.0f ? a / length : a );
                break;
            }
            case IROp::eComponent:
                result = core::float4{ a[instruction.mImmediate] };
                break;
            case IROp::eAppend: {
                core::u32 next{};

                for ( core::usize i{}; i < values.size(); ++i ) {
                    for ( core::u32 j{}; j < widths[i]; ++j ) {
                        result[next++] = values[i][j];
                    }
                }

                break;
            }
            case IROp::eSwizzle:
                for ( core::u32 i{}; i < GetComponentCount( instruction.mType ); ++i ) {
                    result[i] = a[( instruction.mImmediate >> ( i * kSwizzleIndexBits ) ) & kSwizzleIndexMask];
                }

                break;
            case IROp::eConvert:
                return mIR.mInstructions[instruction.mArguments[0]].mConstant.Convert( instruction.mType );
            case IROp::eHsvToRgb:
                result = core::float4{ HsvToRgb( core::float3{ a } ), 0.0f };
                break;
            case IROp::eRgbToHsv:
                result = core::float4{ RgbToHsv( core::float3{ a } ), 0.0f };
                break;
            default:
                return eastl::nullopt;
        }

        Value folded{ .mType = instruction.mType };

        for ( core::u32 i{}; i < GetComponentCount( instruction.mType ); ++i ) {
            folded.mNumber[i] = result[i];
        }

        return folded;
    }

    auto IRBuilder::Finish() -> MaterialIR {
        MKT_BEGIN_PROFILER();

        auto &instructions{ mIR.mInstructions };
        eastl::vector<bool> live( instructions.size(), false );

        for ( const auto &output: mIR.mOutputs ) {
            if ( output.mValue < live.size() ) {
                live[output.mValue] = true;
            }
        }

        // An input that failed to evaluate ( a node that emitted nothing, a link that does not
        // convert ) is kInvalidIRValue, and its diagnostic is already recorded: it stays invalid.
        const auto markLive{ [&live]( const IRValue value ) {
            if ( value < live.size() ) {
                live[value] = true;
            }
        } };

        // Arguments always precede their users, so one backward sweep finds every live value.
        for ( core::usize i{ instructions.size() }; i-- > 0; ) {
            if ( !live[i] ) {
                continue;
            }

            for ( const auto argument: instructions[i].mArguments ) {
                markLive( argument );
            }

            for ( const auto argument: instructions[i].mExtra ) {
                markLive( argument );
            }
        }

        eastl::vector<IRValue> remap( instructions.size(), kInvalidIRValue );
        const auto remapped{ [&remap]( const IRValue value ) { return value < remap.size() ? remap[value] : kInvalidIRValue; } };
        eastl::vector<IRInstruction> kept{};

        for ( core::usize i{}; i < instructions.size(); ++i ) {
            if ( !live[i] ) {
                continue;
            }

            auto instruction{ instructions[i] };

            for ( auto &argument: instruction.mArguments ) {
                argument = remapped( argument );
            }

            for ( auto &argument: instruction.mExtra ) {
                argument = remapped( argument );
            }

            remap[i] = core::as<IRValue>( kept.size() );
            kept.push_back( eastl::move( instruction ) );
        }

        for ( auto &output: mIR.mOutputs ) {
            output.mValue = remapped( output.mValue );
        }

        instructions = eastl::move( kept );
        mKnown.clear();

        return eastl::move( mIR );
    }
}// namespace mikoto::material::graph
