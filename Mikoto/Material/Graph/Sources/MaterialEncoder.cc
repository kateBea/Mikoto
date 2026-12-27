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
#include <EASTL/algorithm.h>
#include <EASTL/bitset.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <Core/Profiler.hh>

#include <Material/Graph/MaterialCodegen.hh>
#include <Material/Graph/MaterialEncoder.hh>
#include <Material/Graph/MaterialParameterCollection.hh>

namespace mikoto::material::graph {
    using Output = MaterialGraphOutput;
    using Operation = MaterialGraphOperation;
    using Fields = eastl::array<IRValue, kMaterialGraphOutputCount>;

    static constexpr eastl::array<eastl::string_view, kMaterialGraphOutputCount> kFieldNames{
        "Color", "Metallic", "Roughness", "EmissionStrength", "EmissionColor", "Opacity", "Normal", "Density",
        "CoatWeight", "FuzzWeight", "TransmissionWeight", "ThinFilmWeight", "SpecularWeight", "CoatRoughness", "SubsurfaceWeight", "FuzzColor",
    };

    // OpenPBR's defaults, as the surface node's pins: what a closure that does not set a field
    // ( emission, volume ) mixes with.
    static constexpr core::float4 kDefaultColor{ 0.8f, 0.8f, 0.8f, 1.0f };
    static constexpr core::float4 kBlack{ 0.0f, 0.0f, 0.0f, 1.0f };
    static constexpr core::float4 kWhite{ 1.0f };
    static constexpr core::f32 kDefaultRoughness{ 0.3f };

    // Convert immediates: from width, to width, whether the result is a color.
    static constexpr core::u32 kConvertToShift{ 4 };
    static constexpr core::u32 kConvertColorShift{ 8 };
    static constexpr core::u32 kAppendSecondShift{ 4 };
    static constexpr core::u32 kTransformFromShift{ 8 };
    static constexpr core::u32 kTransformSpaceMask{ 0xFF };

    MKT_NODISCARD static constexpr auto Field( Output output ) -> core::usize {
        return static_cast<core::usize>( output );
    }

    MKT_NODISCARD static constexpr auto Bit( core::usize field ) -> core::u32 {
        return 1u << field;
    }

    MKT_NODISCARD static auto IsColorDomain( MaterialDomain domain ) -> bool {
        return domain == MaterialDomain::eSkybox || domain == MaterialDomain::ePostProcess ||
               domain == MaterialDomain::eParticle || domain == MaterialDomain::eText;
    }

    auto LowerClosures( const MaterialIR &ir, MaterialDomain domain ) -> LoweredMaterial {
        MKT_BEGIN_PROFILER();

        IRBuilder builder{};
        LoweredMaterial result{};
        const auto count{ ir.mInstructions.size() };
        eastl::vector<IRValue> remap( count, kInvalidIRValue );
        eastl::vector<eastl::optional<Fields>> closures( count );

        // A volume's density, or a surface's iris.
        const auto density{ builder.Constant( Value::Float( domain == MaterialDomain::eVolume ? 1.0f : 0.0f ) ) };

        const auto defaults{ [&builder, density]() {
            Fields fields{};
            fields[Field( Output::eColor )] = builder.Constant( Value::Color( kDefaultColor ) );
            fields[Field( Output::eMetallic )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eRoughness )] = builder.Constant( Value::Float( kDefaultRoughness ) );
            fields[Field( Output::eEmissionStrength )] = builder.Constant( Value::Float( 1.0f ) );
            fields[Field( Output::eEmissionColor )] = builder.Constant( Value::Color( kBlack ) );
            fields[Field( Output::eOpacity )] = builder.Constant( Value::Float( 1.0f ) );
            fields[Field( Output::eNormal )] = builder.Input( MaterialInput::eWorldNormal );
            fields[Field( Output::eDensity )] = density;
            fields[Field( Output::eCoatWeight )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eFuzzWeight )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eTransmissionWeight )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eThinFilmWeight )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eSpecularWeight )] = builder.Constant( Value::Float( 1.0f ) );
            fields[Field( Output::eCoatRoughness )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eSubsurfaceWeight )] = builder.Constant( Value::Float( 0.0f ) );
            fields[Field( Output::eFuzzColor )] = builder.Constant( Value::Color( kWhite ) );
            return fields;
        } };

        const auto emit{ [&builder]( IROp op, std::initializer_list<IRValue> arguments ) {
            return builder.Emit( op, { arguments.begin(), arguments.size() } );
        } };

        for ( core::usize i{}; i < count; ++i ) {
            const auto &instruction{ ir.mInstructions[i] };
            eastl::fixed_vector<IRValue, kMaxIRArguments, false> arguments{};

            for ( const auto argument: instruction.mArguments ) {
                arguments.push_back( remap[argument] );
            }

            const auto mapped{ [&]( core::usize index ) {
                const auto extra{ instruction.mExtra[index] };
                return extra < remap.size() ? remap[extra] : kInvalidIRValue;
            } };
            const auto closure{ [&]( core::usize index ) -> const Fields & { return *closures[instruction.mArguments[index]]; } };

            builder.SetSource( instruction.mSource );

            switch ( instruction.mOp ) {
                case IROp::eOpenPbr: {
                    // Arguments, then extras, in the surface node's pin order ( kOpenPbrSurfacePins ).
                    auto fields{ defaults() };

                    for ( core::usize pin{}; pin < kOpenPbrSurfaceFixedPins; ++pin ) {
                        fields[Field( kOpenPbrSurfacePins[pin].mOutput )] = arguments[pin];
                    }

                    // An extra that failed to evaluate keeps OpenPBR's default.
                    for ( core::usize extra{}; extra < instruction.mExtra.size() && kOpenPbrSurfaceFixedPins + extra < kOpenPbrSurfacePins.size(); ++extra ) {
                        if ( const auto value{ mapped( extra ) }; value != kInvalidIRValue ) {
                            fields[Field( kOpenPbrSurfacePins[kOpenPbrSurfaceFixedPins + extra].mOutput )] = value;
                        }
                    }

                    closures[i] = fields;
                    break;
                }
                case IROp::eEmission: {
                    auto fields{ defaults() };
                    fields[Field( Output::eColor )] = builder.Constant( Value::Color( kBlack ) );
                    fields[Field( Output::eEmissionColor )] = arguments[0];
                    fields[Field( Output::eEmissionStrength )] = arguments[1];
                    closures[i] = fields;
                    break;
                }
                case IROp::eVolume: {
                    auto fields{ defaults() };
                    fields[Field( Output::eColor )] = arguments[0];
                    fields[Field( Output::eDensity )] = arguments[1];
                    closures[i] = fields;
                    break;
                }
                case IROp::eMixClosure: {
                    const auto &a{ closure( 0 ) };
                    const auto &b{ closure( 1 ) };
                    Fields fields{};

                    for ( core::usize field{}; field < kMaterialGraphOutputCount; ++field ) {
                        fields[field] = emit( IROp::eLerp, { a[field], b[field], arguments[2] } );
                    }

                    fields[Field( Output::eNormal )] = emit( IROp::eNormalize, { fields[Field( Output::eNormal )] } );
                    closures[i] = fields;
                    break;
                }
                case IROp::eAddClosure: {
                    // Light adds up; the first shader keeps the surface's shape.
                    const auto &a{ closure( 0 ) };
                    const auto &b{ closure( 1 ) };
                    auto fields{ a };
                    const auto emitted{ [&]( const Fields &f ) {
                        return emit( IROp::eMultiply, { f[Field( Output::eEmissionColor )], f[Field( Output::eEmissionStrength )] } );
                    } };

                    fields[Field( Output::eColor )] = emit( IROp::eAdd, { a[Field( Output::eColor )], b[Field( Output::eColor )] } );
                    fields[Field( Output::eEmissionColor )] = emit( IROp::eAdd, { emitted( a ), emitted( b ) } );
                    fields[Field( Output::eEmissionStrength )] = builder.Constant( Value::Float( 1.0f ) );
                    fields[Field( Output::eOpacity )] = emit( IROp::eSaturate, { emit( IROp::eAdd, { a[Field( Output::eOpacity )], b[Field( Output::eOpacity )] } ) } );
                    fields[Field( Output::eDensity )] = emit( IROp::eAdd, { a[Field( Output::eDensity )], b[Field( Output::eDensity )] } );
                    closures[i] = fields;
                    break;
                }
                default:
                    remap[i] = builder.Copy( ir, instruction, arguments );
                    break;
            }
        }

        // The fields this domain authors.
        Fields fields{};
        fields.fill( kInvalidIRValue );

        const auto closureOutput{ [&]( eastl::string_view name ) -> const Fields * {
            const auto value{ ir.FindOutput( name ) };
            return value < count && closures[value] ? &*closures[value] : nullptr;
        } };

        if ( domain == MaterialDomain::eVolume ) {
            if ( const auto *volume{ closureOutput( "Volume" ) } ) {
                fields[Field( Output::eColor )] = ( *volume )[Field( Output::eColor )];
                fields[Field( Output::eDensity )] = ( *volume )[Field( Output::eDensity )];
            }
        }
        else if ( domain == MaterialDomain::eVideo ) {
            // A video material's graph sets its tint and luminance ( VideoMaterial ).
            const auto tint{ ir.FindOutput( kVideoTintOutput ) };
            const auto luminance{ ir.FindOutput( kVideoLuminanceOutput ) };
            fields[Field( Output::eColor )] = tint < count ? remap[tint] : kInvalidIRValue;
            fields[Field( Output::eEmissionStrength )] = luminance < count ? remap[luminance] : kInvalidIRValue;
        }
        else if ( IsColorDomain( domain ) ) {
            const auto color{ ir.FindOutput( "Color" ) };
            const auto opacity{ ir.FindOutput( "Opacity" ) };
            fields[Field( Output::eColor )] = color < count ? remap[color] : kInvalidIRValue;
            fields[Field( Output::eOpacity )] = opacity < count ? remap[opacity] : kInvalidIRValue;
        }
        else if ( const auto *surface{ closureOutput( "Surface" ) } ) {
            fields = *surface;

            if ( fields[Field( Output::eDensity )] == density ) {
                fields[Field( Output::eDensity )] = kInvalidIRValue;
            }
        }

        for ( core::usize field{}; field < kMaterialGraphOutputCount; ++field ) {
            if ( fields[field] != kInvalidIRValue ) {
                builder.AddOutput( kFieldNames[field], fields[field] );
            }
        }

        result.mDiagnostics = builder.GetDiagnostics();
        result.mIR = builder.Finish();

        for ( core::usize field{}; field < kMaterialGraphOutputCount; ++field ) {
            result.mFields[field] = result.mIR.FindOutput( kFieldNames[field] );
        }

        return result;
    }

    MKT_NODISCARD static auto GetOperation( IROp op ) -> eastl::optional<Operation> {
        switch ( op ) {
            case IROp::eConstant:
            case IROp::eParameter: return Operation::eLiteral;
            case IROp::eInput: return Operation::eInput;
            case IROp::eAdd: return Operation::eAdd;
            case IROp::eSubtract: return Operation::eSubtract;
            case IROp::eMultiply: return Operation::eMultiply;
            case IROp::eDivide: return Operation::eDivide;
            case IROp::ePower: return Operation::ePower;
            case IROp::eMinimum: return Operation::eMinimum;
            case IROp::eMaximum: return Operation::eMaximum;
            case IROp::eAbsolute: return Operation::eAbsolute;
            case IROp::eFloor: return Operation::eFloor;
            case IROp::eFraction: return Operation::eFraction;
            case IROp::eSaturate: return Operation::eSaturate;
            case IROp::eOneMinus: return Operation::eOneMinus;
            case IROp::eSine: return Operation::eSine;
            case IROp::eCosine: return Operation::eCosine;
            case IROp::eClamp: return Operation::eClamp;
            case IROp::eLerp: return Operation::eLerp;
            case IROp::eStep: return Operation::eStep;
            case IROp::eSmoothStep: return Operation::eSmoothStep;
            case IROp::eSelect: return Operation::eSelect;
            case IROp::eDot: return Operation::eDot;
            case IROp::eCross: return Operation::eCross;
            case IROp::eNormalize: return Operation::eNormalize;
            case IROp::eLength: return Operation::eLength;
            case IROp::eComponent: return Operation::eComponent;
            case IROp::eAppend: return Operation::eAppend;
            case IROp::eSwizzle: return Operation::eSwizzle;
            case IROp::eConvert: return Operation::eConvert;
            case IROp::eTransform: return Operation::eTransform;
            case IROp::eSample2D: return Operation::eTexture2D;
            case IROp::eSampleCube: return Operation::eTextureCube;
            case IROp::eNormalMap: return Operation::eNormalMap;
            case IROp::eNoise: return Operation::eNoise;
            case IROp::eVoronoi: return Operation::eVoronoi;
            case IROp::eMaterialXNoise: return Operation::eMaterialXNoise;
            case IROp::eMaterialXFractal: return Operation::eMaterialXFractal;
            case IROp::eMaterialXCellNoise: return Operation::eMaterialXCellNoise;
            case IROp::eMaterialXWorley: return Operation::eMaterialXWorley;
            case IROp::eHsvToRgb: return Operation::eHsvToRgb;
            case IROp::eRgbToHsv: return Operation::eRgbToHsv;
            default: return eastl::nullopt;
        }
    }

    // A literal as the VM keeps it: scalars splatted.
    MKT_NODISCARD static auto ToRegisterValue( const Value &value ) -> core::float4 {
        const auto number{ value.AsFloat4() };
        return GetComponentCount( value.mType ) == 1 ? core::float4{ number.x } : number;
    }

    // A value that an output keeps.
    struct ProgramStore {
        core::usize mField{};
        IRValue mValue{};
    };

    struct ProgramSchedule {
        eastl::vector<IRInstruction> mCode{};
        eastl::vector<ProgramStore> mStores{};
    };

    // Values nothing has to be worked out for: made again beside each use, they hold no register in between.
    MKT_NODISCARD static auto IsLeaf( const IRInstruction &instruction ) -> bool {
        return instruction.mArguments.empty();
    }

    // The same instructions in an order that keeps few values at once: what needs the most room comes first
    // ( Sethi and Ullman, "The Generation of Optimal Code for Arithmetic Expressions", 1970 ), and each output is
    // finished before the next begins.
    class ProgramScheduler {
    public:
        explicit ProgramScheduler( const eastl::vector<IRInstruction> &code )
            : mSource{ code },
              mRoom( code.size(), 0 ),
              mPlaces( code.size(), kInvalidIRValue ) {
            for ( core::usize i{}; i < code.size(); ++i ) {
                auto rooms{ GetSortedArguments( code[i] ) };
                mRoom[i] = 1;

                for ( core::usize argument{}; argument < rooms.size(); ++argument ) {
                    mRoom[i] = eastl::max( mRoom[i], mRoom[rooms[argument]] + core::as<core::u32>( argument ) );
                }
            }
        }

        MKT_NODISCARD auto Run( const eastl::vector<ProgramStore> &stores ) -> ProgramSchedule {
            for ( const auto &store: stores ) {
                mResult.mStores.push_back( { store.mField, Place( store.mValue ) } );
            }

            return eastl::move( mResult );
        }

    private:
        using Arguments = eastl::fixed_vector<IRValue, kMaxIRArguments, false>;

        // An instruction's arguments come before it, so their room is known.
        MKT_NODISCARD auto GetSortedArguments( const IRInstruction &instruction ) const -> Arguments {
            Arguments arguments{ instruction.mArguments.begin(), instruction.mArguments.end() };
            eastl::stable_sort( arguments.begin(), arguments.end(), [this]( const IRValue a, const IRValue b ) { return mRoom[a] > mRoom[b]; } );
            return arguments;
        }

        auto Place( const IRValue value ) -> IRValue {
            const auto &source{ mSource[value] };

            if ( !IsLeaf( source ) && mPlaces[value] != kInvalidIRValue ) {
                return mPlaces[value];
            }

            // What takes room first, then the leaves.
            for ( const auto argument: GetSortedArguments( source ) ) {
                if ( !IsLeaf( mSource[argument] ) ) {
                    ( void )Place( argument );
                }
            }

            auto instruction{ source };

            for ( auto &argument: instruction.mArguments ) {
                argument = Place( argument );
            }

            mResult.mCode.push_back( eastl::move( instruction ) );
            mPlaces[value] = core::as<IRValue>( mResult.mCode.size() - 1 );
            return mPlaces[value];
        }

    private:
        const eastl::vector<IRInstruction> &mSource;
        eastl::vector<core::u32> mRoom{};
        eastl::vector<IRValue> mPlaces{};
        ProgramSchedule mResult{};
    };

    auto EncodeProgram( const MaterialIR &ir, MaterialDomain domain, const EncodeOptions &options ) -> EncodeResult {
        MKT_BEGIN_PROFILER();

        EncodeResult result{};
        const auto lowered{ LowerClosures( ir, domain ) };

        // Options follow the order of ir's parameters; lowering may reorder them, so match by name.
        // Collection entries read the collection; a missing entry reads zero.
        const auto parameterValue{ [&]( const IRParameter &parameter ) -> Value {
            if ( !parameter.mCollection.empty() ) {
                const auto value{ GetCollectionValue( parameter.mCollection, parameter.mName ) };
                return value && value->mType == parameter.mDefault.mType ? *value : parameter.mDefault;
            }

            for ( core::usize i{}; i < ir.mParameters.size() && i < options.mParameters.size(); ++i ) {
                const auto &candidate{ ir.mParameters[i] };

                if ( candidate.mName == parameter.mName && candidate.mCollection.empty() && options.mParameters[i].mType == parameter.mDefault.mType ) {
                    return options.mParameters[i];
                }
            }

            return parameter.mDefault;
        } };
        auto &program{ result.mProgram };
        auto &header{ program.mHeader.mOptions };

        result.mDiagnostics = lowered.mDiagnostics;

        const auto fail{ [&result]( NodeID node, eastl::string_view message ) {
            result.mDiagnostics.push_back( { node, eastl::string{ message } } );
        } };

        const auto isIdentityColor{ [&]( IRValue value ) {
            const auto &instruction{ lowered.mIR.mInstructions[value] };
            const auto input{ static_cast<MaterialInput>( instruction.mImmediate ) };
            return instruction.mOp == IROp::eInput && ( input == MaterialInput::eSceneColor || input == MaterialInput::eParticleColor );
        } };

        // Which outputs need code; constants go to the header.
        eastl::vector<ProgramStore> stores{};

        for ( core::usize field{}; field < kMaterialGraphOutputCount; ++field ) {
            const auto value{ lowered.mFields[field] };
            const auto bit{ Bit( field ) };

            if ( value == kInvalidIRValue ) {
                continue;
            }

            // An unlinked normal leaves the geometric normal alone; an unmodified scene or
            // particle color is an identity that needs no program.
            if ( ( field == Field( Output::eNormal ) && !( options.mConnectedOutputs & bit ) ) ||
                 ( field == Field( Output::eColor ) && IsColorDomain( domain ) && isIdentityColor( value ) ) ) {
                continue;
            }

            header.y |= bit;
            header.w |= options.mConnectedOutputs & bit;

            // A linked constant normal still overrides shading, so it runs as code.
            if ( lowered.mIR.IsConstant( value ) && field != Field( Output::eNormal ) ) {
                header.z |= bit;
                program.mHeader.mValues[field] = ToRegisterValue( lowered.mIR.mInstructions[value].mConstant );
                continue;
            }

            stores.push_back( { field, value } );
        }

        NodeID crowded{ kInvalidNodeID };

        // Writes the instructions; false where they need more registers than there are.
        const auto encode{ [&]( const eastl::vector<IRInstruction> &code, const eastl::vector<ProgramStore> &stores, const bool storesEarly ) -> bool {
            const auto pushStore{ [&program]( const ProgramStore &store, const core::u32 source ) {
                program.mInstructions.push_back( MaterialGraphInstruction{
                    .mOperation = core::uint4{
                        static_cast<core::u32>( Operation::eStore ) | ( Bit( store.mField ) << kMaterialGraphOutputMaskShift ),
                        ( kMaterialGraphNoRegister & kMaterialGraphFieldMask ) << kMaterialGraphDestinationShift | ( source & kMaterialGraphFieldMask ) << kMaterialGraphSource0Shift,
                        0,
                        static_cast<core::u32>( store.mField ),
                    },
                } );
            } };

            program.mInstructions.clear();
            result.mDiagnostics = lowered.mDiagnostics;

            // Each instruction is tagged with the outputs it feeds.
            eastl::vector<core::u32> outputMasks( code.size(), 0 );
            eastl::vector<core::usize> lastUse( code.size(), 0 );

            for ( const auto &store: stores ) {
                outputMasks[store.mValue] |= Bit( store.mField );
            }

            for ( core::usize i{ code.size() }; i-- > 0; ) {
                for ( const auto argument: code[i].mArguments ) {
                    outputMasks[argument] |= outputMasks[i];

                    if ( outputMasks[i] ) {
                        lastUse[argument] = eastl::max( lastUse[argument], i );
                    }
                }
            }

            // Samples feeding a normal map read data, not color: no sRGB decode.
            eastl::vector<bool> dataSamples( code.size(), false );

            for ( const auto &instruction: code ) {
                if ( instruction.mOp != IROp::eNormalMap ) {
                    continue;
                }

                auto source{ instruction.mArguments[0] };

                while ( code[source].mOp == IROp::eConvert || code[source].mOp == IROp::eSwizzle || code[source].mOp == IROp::eComponent ) {
                    source = code[source].mArguments[0];
                }

                dataSamples[source] = true;
            }

            // Early, an output is stored as soon as it is known, and gives its register back.
            for ( const auto &store: stores ) {
                lastUse[store.mValue] = storesEarly ? eastl::max( lastUse[store.mValue], core::usize{ store.mValue } ) : code.size();
            }

            eastl::vector<core::u32> registers( code.size(), kMaterialGraphNoRegister );
            eastl::bitset<kMaterialGraphRegisterCount> allocated{};

            const auto pack{ []( core::u32 value, core::u32 shift ) { return ( value & kMaterialGraphFieldMask ) << shift; } };

            for ( core::usize i{}; i < code.size(); ++i ) {
                const auto &instruction{ code[i] };

                if ( !outputMasks[i] || instruction.mOp == IROp::eTexture ) {
                    continue;
                }

                const auto operation{ GetOperation( instruction.mOp ) };

                if ( !operation ) {
                    fail( instruction.mSource, eastl::string{ GetOpName( instruction.mOp ) } + " is not supported by the material interpreter yet." );
                    continue;
                }

                MaterialGraphInstruction encoded{};
                eastl::fixed_vector<core::u32, kMaxIRArguments, false> sources{};
                const bool sample{ instruction.mOp == IROp::eSample2D || instruction.mOp == IROp::eSampleCube };

                for ( core::usize a{ sample ? 1u : 0u }; a < instruction.mArguments.size(); ++a ) {
                    sources.push_back( registers[instruction.mArguments[a]] );
                }

                while ( sources.size() < kMaxIRArguments ) {
                    sources.push_back( kMaterialGraphNoRegister );
                }

                // Sources are read before the destination is written, so dying sources free first.
                for ( const auto argument: instruction.mArguments ) {
                    const auto r{ registers[argument] };

                    if ( lastUse[argument] == i && r != kMaterialGraphNoRegister && allocated.test( r ) ) {
                        allocated.reset( r );
                    }
                }

                core::u32 destination{ kMaterialGraphNoRegister };

                for ( core::u32 r{}; r < kMaterialGraphRegisterCount; ++r ) {
                    if ( !allocated.test( r ) ) {
                        destination = r;
                        allocated.set( r );
                        break;
                    }
                }

                if ( destination == kMaterialGraphNoRegister ) {
                    crowded = instruction.mSource;
                    return false;
                }

                registers[i] = destination;

                const auto argumentWidth{ [&]( core::usize index ) {
                    return GetComponentCount( code[instruction.mArguments[index]].mType );
                } };

                core::u32 immediate{ instruction.mImmediate };

                switch ( instruction.mOp ) {
                    case IROp::eConstant:
                        encoded.mValue = ToRegisterValue( instruction.mConstant );
                        break;
                    case IROp::eParameter: {
                        encoded.mValue = ToRegisterValue( parameterValue( lowered.mIR.mParameters[instruction.mImmediate] ) );
                        break;
                    }
                    case IROp::eDot:
                    case IROp::eNormalize:
                    case IROp::eLength:
                        immediate = argumentWidth( 0 );
                        break;
                    case IROp::eAppend:
                        if ( instruction.mArguments.size() != 2 ) {
                            fail( instruction.mSource, "The interpreter appends two values at a time." );
                        }

                        immediate = argumentWidth( 0 ) | ( argumentWidth( 1 ) << kAppendSecondShift );
                        break;
                    case IROp::eConvert:
                        immediate = argumentWidth( 0 ) | ( GetComponentCount( instruction.mType ) << kConvertToShift ) |
                                    ( instruction.mType == ValueType::eColor ? 1u << kConvertColorShift : 0u );
                        break;
                    case IROp::eTransform:
                        if ( ( immediate & kTransformSpaceMask ) == static_cast<core::u32>( MaterialSpace::eView ) ||
                             ( immediate >> kTransformFromShift ) == static_cast<core::u32>( MaterialSpace::eView ) ) {
                            fail( instruction.mSource, "The interpreter has no view space yet; transform between tangent and world space." );
                        }

                        break;
                    case IROp::eSample2D:
                    case IROp::eSampleCube:
                        immediate = ( dataSamples[i] || ( instruction.mImmediate & kSampleLinearData ) != 0 ? 0u : kMaterialGraphColorTextureBit ) |
                                    ( instruction.mImmediate & kSampleAddressing );
                        break;
                    default:
                        break;
                }

                encoded.mOperation = core::uint4{
                    static_cast<core::u32>( *operation ) | ( outputMasks[i] << kMaterialGraphOutputMaskShift ),
                    pack( destination, kMaterialGraphDestinationShift ) | pack( sources[0], kMaterialGraphSource0Shift ) | pack( sources[1], kMaterialGraphSource1Shift ),
                    sample ? code[instruction.mArguments[0]].mImmediate : pack( sources[2], kMaterialGraphSource2Shift ) | pack( sources[3], kMaterialGraphSource3Shift ),
                    immediate,
                };

                program.mInstructions.push_back( encoded );

                for ( const auto &store: stores ) {
                    if ( storesEarly && store.mValue == i ) {
                        pushStore( store, destination );
                    }
                }

                if ( storesEarly && lastUse[i] <= i ) {
                    allocated.reset( destination );
                }
            }

            for ( const auto &store: stores ) {
                if ( !storesEarly ) {
                    pushStore( store, registers[store.mValue] );
                }
            }

            return true;
        } };

        // As written first: graphs that fit keep their program, and with it the shader made for it.
        if ( !encode( lowered.mIR.mInstructions, stores, false ) ) {
            const auto schedule{ ProgramScheduler{ lowered.mIR.mInstructions }.Run( stores ) };

            if ( !encode( schedule.mCode, schedule.mStores, true ) ) {
                fail( crowded, "The material is too complex for the interpreter: it needs more than 12 values at once." );
                return result;
            }
        }

        if ( program.mInstructions.size() > kMaterialGraphMaxInstructions ) {
            fail( kInvalidNodeID, "The material exceeds the interpreter's instruction limit." );
        }

        program.mTextures = lowered.mIR.mTextures;

        // Instance values of texture parameters replace their slots.
        for ( const auto &parameter: lowered.mIR.mParameters ) {
            if ( parameter.mTextureSlot != kNoTextureSlot ) {
                program.mTextures[parameter.mTextureSlot] = parameterValue( parameter ).mTexture;
            }
        }

        program.mShapeHash = HashProgramShape( program );
        header.x = core::as<core::u32>( program.mInstructions.size() );
        return result;
    }
}// namespace mikoto::material::graph
