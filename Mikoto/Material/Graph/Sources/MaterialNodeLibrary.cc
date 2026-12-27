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
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Material/Graph/MaterialNodeLibrary.hh>
#include <Renderer/Core/LightUnits.hh>

namespace mikoto::material::graph {
    using T = ValueType;
    using C = NodeCategory;
    using I = MaterialInput;

    static constexpr eastl::array<eastl::string_view, static_cast<core::usize>( MaterialDomain::eCount )> kDomainNames{
        "Surface", "Volume", "Terrain", "Skybox", "PostProcess", "Particle", "Text", "Video",
    };

    static constexpr eastl::array<eastl::string_view, static_cast<core::usize>( C::eOutput ) + 1> kCategoryNames{
        "Input", "Constant", "Parameter", "Math", "Vector", "Texture", "Procedural", "Shader", "Utility", "Function", "Output",
    };

    static constexpr DomainMask kShaded{ DomainBit( MaterialDomain::eSurface ) | DomainBit( MaterialDomain::eTerrain ) };
    static constexpr DomainMask kColored{ DomainBit( MaterialDomain::eSkybox ) | DomainBit( MaterialDomain::ePostProcess ) |
                                          DomainBit( MaterialDomain::eParticle ) | DomainBit( MaterialDomain::eText ) };
    static constexpr DomainMask kPostProcess{ DomainBit( MaterialDomain::ePostProcess ) };
    static constexpr DomainMask kParticle{ DomainBit( MaterialDomain::eParticle ) };
    static constexpr DomainMask kVolume{ DomainBit( MaterialDomain::eVolume ) };
    static constexpr DomainMask kTerrain{ DomainBit( MaterialDomain::eTerrain ) };
    static constexpr DomainMask kVideo{ DomainBit( MaterialDomain::eVideo ) };
    static constexpr DomainMask kGeometry{ kShaded | kParticle | kVolume };

    // OpenPBR's defaults for the surface node's pins.
    static constexpr core::float4 kDefaultBaseColor{ 0.8f, 0.8f, 0.8f, 1.0f };
    static constexpr core::f32 kDefaultRoughness{ 0.3f };
    static constexpr core::f32 kHalf{ 0.5f };

    // The Eye node's defaults.
    static constexpr core::float4 kScleraColor{ 0.78f, 0.74f, 0.7f, 1.0f };
    static constexpr core::float4 kIrisColor{ 0.12f, 0.2f, 0.26f, 1.0f };
    static constexpr core::float4 kFlatNormal{ 0.5f, 0.5f, 1.0f, 0.0f };

    auto GetDomainName( MaterialDomain domain ) -> eastl::string_view {
        return kDomainNames[static_cast<core::usize>( domain )];
    }

    auto ParseDomain( eastl::string_view name ) -> eastl::optional<MaterialDomain> {
        for ( core::usize i{}; i < kDomainNames.size(); ++i ) {
            if ( kDomainNames[i] == name ) {
                return static_cast<MaterialDomain>( i );
            }
        }

        return eastl::nullopt;
    }

    auto GetCategoryName( NodeCategory category ) -> eastl::string_view {
        return kCategoryNames[static_cast<core::usize>( category )];
    }

    // Pin helpers.
    MKT_NODISCARD static auto Pin( eastl::string_view name, ValueType type, Value value = {} ) -> PinDescriptor {
        if ( value.mType == ValueType::eNone && IsNumeric( type ) ) {
            value = Value::Float( 0.0f ).Convert( type );
        }

        return PinDescriptor{ .mName = name, .mType = type, .mDefault = value };
    }

    MKT_NODISCARD static auto Number( eastl::string_view name, core::f32 value = 0.0f ) -> PinDescriptor {
        return PinDescriptor{ .mName = name, .mType = ValueType::eNone, .mDefault = Value::Float( value ) };
    }

    MKT_NODISCARD static auto FromInput( eastl::string_view name, ValueType type, MaterialInput input ) -> PinDescriptor {
        auto pin{ Pin( name, type ) };
        pin.mDefaultInput = input;
        return pin;
    }

    MKT_NODISCARD static auto Out( eastl::string_view name, ValueType type = ValueType::eNone ) -> PinDescriptor {
        return PinDescriptor{ .mName = name, .mType = type };
    }

    // Emitters.
    template<IROp Op>
    static auto EmitOp( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mBuilder.Emit( Op, context.mInputs ) );
    }

    template<MaterialInput Input>
    static auto EmitInput( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mBuilder.Input( Input ) );
    }

    static auto EmitUV( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mBuilder.Input( context.mSettings.mOption ? I::eUV1 : I::eUV0 ) );
    }

    template<ValueType Type>
    static auto EmitConstant( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mBuilder.Constant( context.mSettings.mValue.Convert( Type ) ) );
    }

    template<ValueType Type>
    static auto EmitParameter( NodeEmitContext &context ) -> void {
        const auto &settings{ context.mSettings };
        auto value{ settings.mValue.Convert( Type ) };
        value.mType = Type;

        const IRParameter parameter{ settings.mName, settings.mGroup, value };
        context.mOutputs.push_back( IsTexture( Type ) ? context.mBuilder.TextureParameter( parameter ) : context.mBuilder.Parameter( parameter ) );
    }

    // A collection entry: a parameter whose value the collection supplies at encode time.
    template<ValueType Type>
    static auto EmitCollection( NodeEmitContext &context ) -> void {
        const auto &settings{ context.mSettings };
        const IRParameter parameter{ .mName = settings.mEntry, .mDefault = Value::Vector( GetComponentCount( Type ), {} ), .mCollection = settings.mName };
        context.mOutputs.push_back( context.mBuilder.Parameter( parameter ) );
    }

    static auto EmitIdentity( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mInputs[0] );
    }

    static auto EmitSample2D( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        const auto linear{ ( context.mSettings.mOption & kSampleLinearBit ) != 0 };
        const auto addressing{ context.mSettings.mOption & kSampleAddressing };
        const auto color{ builder.Emit( IROp::eSample2D, context.mInputs, ( linear ? kSampleLinearData : 0u ) | addressing ) };
        context.mOutputs.push_back( color );
        context.mOutputs.push_back( builder.Swizzle( color, "rgb" ) );
        context.mOutputs.push_back( builder.Swizzle( color, "a" ) );
    }

    // MaterialX noise: a scalar and a vector result; whichever no output reads is dropped.
    template<IROp Op>
    static auto EmitMaterialXNoise( NodeEmitContext &context ) -> void {
        const auto option{ context.mSettings.mOption };
        const core::u32 dimensions{ ( option & kNoisePlanarBit ) != 0 ? 2u : 3u };
        const bool solid{ ( option & kNoiseSolidCellsBit ) != 0 };
        const auto octaves{ GetNoiseOctaves( option ) };

        for ( const core::u32 width: { 1u, kMaterialXNoiseMaxWidth } ) {
            context.mOutputs.push_back( context.mBuilder.Emit( Op, context.mInputs, PackMaterialXNoise( dimensions, width, solid, octaves ) ) );
        }
    }

    static auto EmitSampleCube( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        const auto color{ builder.Emit( IROp::eSampleCube, context.mInputs ) };
        context.mOutputs.push_back( color );
        context.mOutputs.push_back( builder.Swizzle( color, "rgb" ) );
    }

    static auto EmitSplit( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        const auto input{ context.mInputs[0] };
        const auto width{ GetComponentCount( builder.GetType( input ) ) };

        for ( core::u32 i{}; i < kMaxComponents; ++i ) {
            const eastl::array arguments{ input };
            context.mOutputs.push_back( i < width ? builder.Emit( IROp::eComponent, arguments, i ) : builder.Constant( Value::Float( 0.0f ) ) );
        }
    }

    static auto EmitSwizzle( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mBuilder.Swizzle( context.mInputs[0], context.mSettings.mName ) );
    }

    static auto EmitTransform( NodeEmitContext &context ) -> void {
        context.mOutputs.push_back( context.mBuilder.Emit( IROp::eTransform, context.mInputs, context.mSettings.mOption ) );
    }

    static auto EmitRemap( NodeEmitContext &context ) -> void {
        // out = toMin + ( value - fromMin ) / ( fromMax - fromMin ) * ( toMax - toMin )
        auto &builder{ context.mBuilder };
        const auto &in{ context.mInputs };
        const auto binary{ [&builder]( IROp op, IRValue a, IRValue b ) {
            const eastl::array arguments{ a, b };
            return builder.Emit( op, arguments );
        } };

        const auto t{ binary( IROp::eDivide, binary( IROp::eSubtract, in[0], in[1] ), binary( IROp::eSubtract, in[2], in[1] ) ) };
        context.mOutputs.push_back( binary( IROp::eAdd, in[3], binary( IROp::eMultiply, t, binary( IROp::eSubtract, in[4], in[3] ) ) ) );
    }

    // Blender's linear Color Ramp: each segment blends towards its stop as the factor
    // crosses it, so the result is piecewise linear and clamped to the end stops.
    static auto EmitColorRamp( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        auto stops{ context.mSettings.mRamp };

        if ( stops.empty() ) {
            stops = { { 0.0f, { 0.0f, 0.0f, 0.0f, 1.0f } }, { 1.0f, core::float4{ 1.0f } } };
        }

        eastl::sort( stops.begin(), stops.end(), []( const ColorStop &a, const ColorStop &b ) { return a.mPosition < b.mPosition; } );

        const auto factor{ context.mInputs[0] };
        const auto binary{ [&builder]( IROp op, IRValue a, IRValue b ) {
            const eastl::array arguments{ a, b };
            return builder.Emit( op, arguments );
        } };
        auto result{ builder.Constant( Value::Color( stops.front().mColor ) ) };

        for ( core::usize i{ 1 }; i < stops.size(); ++i ) {
            const auto start{ builder.Constant( Value::Float( stops[i - 1].mPosition ) ) };
            const auto width{ stops[i].mPosition - stops[i - 1].mPosition };
            const auto t{ width > 0.0f ?
                              builder.Emit( IROp::eSaturate, eastl::array{ binary( IROp::eDivide, binary( IROp::eSubtract, factor, start ), builder.Constant( Value::Float( width ) ) ) } ) :
                              binary( IROp::eStep, start, factor ) };
            const eastl::array blend{ result, builder.Constant( Value::Color( stops[i].mColor ) ), t };
            result = builder.Emit( IROp::eLerp, blend );
        }

        context.mOutputs.push_back( result );
    }

    static auto EmitColorRampAlpha( NodeEmitContext &context ) -> void {
        EmitColorRamp( context );
        context.mOutputs.push_back( context.mBuilder.Swizzle( context.mOutputs.front(), "a" ) );
    }

    // Schlick's shape ( 1994 ) with an exponent of one's own:
    //
    //   base + ( 1 - base ) ( 1 - | n . v | )^exponent
    //
    // The two sides of a thin surface look alike.
    static auto EmitFresnel( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        const auto exponent{ context.mInputs[0] };
        const auto base{ context.mInputs[1] };
        const auto normal{ context.mInputs[2] };

        const auto unary{ [&builder]( IROp op, IRValue a ) { return builder.Emit( op, eastl::array{ a } ); } };
        const auto binary{ [&builder]( IROp op, IRValue a, IRValue b ) { return builder.Emit( op, eastl::array{ a, b } ); } };

        const auto facing{ unary( IROp::eAbsolute, binary( IROp::eDot, unary( IROp::eNormalize, normal ), builder.Input( I::eCameraVector ) ) ) };
        const auto turned{ binary( IROp::ePower, unary( IROp::eSaturate, unary( IROp::eOneMinus, facing ) ), exponent ) };
        context.mOutputs.push_back( builder.Emit( IROp::eLerp, eastl::array{ base, builder.Constant( Value::Float( 1.0f ) ), turned } ) );
    }

    // Air to aqueous humor.
    static constexpr core::f32 kEyeRefraction{ 1.0f / 1.336f };

    // How far across the iris the pupil reaches in a texture; Pupil Size stretches it from there.
    static constexpr core::f32 kEyeTexturePupil{ 0.3f };

    // Softness of the pupil's edge, and the fibers of the drawn iris: how many around it, along it, and how strong.
    static constexpr core::f32 kEyePupilSoftness{ 0.06f };
    static constexpr core::f32 kEyeFibers{ 9.0f };
    static constexpr core::f32 kEyeFiberLength{ 1.5f };
    static constexpr core::f32 kEyeFiberContrast{ 1.1f };
    static constexpr core::u32 kEyeFiberOctaves{ 3 };

    // The drawn iris is this much brighter at the pupil, and darker by the same at its edge.
    static constexpr core::f32 kEyeIrisGradient{ 0.35f };

    // How far an eyeball's normal has turned from the gaze at the rim of the iris ( kIrisRimSine, OpenPbr_Surface.slang ).
    static constexpr core::f32 kEyeRimSine{ 0.5f };

    // An eyeball whose iris is centered in the texture. The view ray bends at the cornea and lands on a plane behind it,
    // so the pupil stays deep in the eye, as Jimenez et al. describe for real-time characters:
    // https://www.iryoku.com/downloads/Next-Generation-Character-Rendering-v6.pptx
    static auto EmitEye( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        const auto &in{ context.mInputs };
        const auto uv{ in[0] };
        const auto scleraColor{ in[1] };
        const auto irisColor{ in[2] };
        const auto irisRadius{ in[3] };
        const auto pupilSize{ in[4] };
        const auto irisDepth{ in[5] };
        const auto limbusWidth{ in[6] };
        const auto limbusDarkness{ in[7] };

        const auto number{ [&builder]( core::f32 value ) { return builder.Constant( Value::Float( value ) ); } };
        const auto unary{ [&builder]( IROp op, IRValue a ) { return builder.Emit( op, eastl::array{ a } ); } };
        const auto binary{ [&builder]( IROp op, IRValue a, IRValue b ) { return builder.Emit( op, eastl::array{ a, b } ); } };
        const auto ternary{ [&builder]( IROp op, IRValue a, IRValue b, IRValue c ) { return builder.Emit( op, eastl::array{ a, b, c } ); } };

        const auto one{ number( 1.0f ) };
        const auto middle{ builder.Constant( Value::Vector( 2, core::float4{ kHalf } ) ) };

        // Across the cornea: 0 in the middle, 1 at the limbus, where it meets the white.
        const auto surface{ binary( IROp::eSubtract, uv, middle ) };
        const auto across{ binary( IROp::eDivide, unary( IROp::eLength, surface ), irisRadius ) };
        const auto edge{ binary( IROp::eSubtract, one, limbusWidth ) };
        const auto iris{ unary( IROp::eOneMinus, ternary( IROp::eSmoothStep, edge, one, across ) ) };

        // Refraction in tangent space: t = -eta v.xy, t.z = -sqrt( 1 - eta^2 ( 1 - v.z^2 ) ).
        const auto toTangent{ static_cast<core::u32>( MaterialSpace::eWorld ) << 8u | static_cast<core::u32>( MaterialSpace::eTangent ) };
        const auto view{ builder.Emit( IROp::eTransform, eastl::array{ builder.Input( I::eCameraVector ) }, toTangent ) };
        const auto along{ builder.Swizzle( view, "xy" ) };
        const auto sideways{ binary( IROp::eDot, along, along ) };
        const auto down{ binary( IROp::ePower, unary( IROp::eOneMinus, binary( IROp::eMultiply, sideways, number( kEyeRefraction * kEyeRefraction ) ) ), number( kHalf ) ) };
        const auto slope{ binary( IROp::eDivide, binary( IROp::eMultiply, along, number( -kEyeRefraction ) ), down ) };

        // The cornea bulges, so the iris lies deepest in the middle and touches it at the limbus.
        const auto bulge{ unary( IROp::eSaturate, unary( IROp::eOneMinus, binary( IROp::eMultiply, across, across ) ) ) };
        const auto depth{ binary( IROp::eMultiply, binary( IROp::eMultiply, irisDepth, irisRadius ), bulge ) };
        const auto seen{ binary( IROp::eAdd, surface, binary( IROp::eMultiply, slope, depth ) ) };

        const auto distance{ binary( IROp::eMaximum, unary( IROp::eLength, seen ), number( 1e-5f ) ) };
        const auto direction{ binary( IROp::eDivide, seen, distance ) };
        const auto radius{ binary( IROp::eDivide, distance, irisRadius ) };

        // From the pupil's edge to the limbus: 0 to 1.
        const auto ring{ unary( IROp::eSaturate, binary( IROp::eDivide, binary( IROp::eSubtract, radius, pupilSize ),
            binary( IROp::eMaximum, unary( IROp::eOneMinus, pupilSize ), number( 1e-3f ) ) ) ) };
        const auto hole{ unary( IROp::eSaturate, binary( IROp::eDivide, radius, binary( IROp::eMaximum, pupilSize, number( 1e-3f ) ) ) ) };
        const auto pupil{ unary( IROp::eOneMinus, ternary( IROp::eSmoothStep, binary( IROp::eSubtract, pupilSize, number( kEyePupilSoftness ) ), pupilSize, radius ) ) };

        // Where a texture of an eye shows this place: its pupil widens and narrows with Pupil Size.
        const auto textured{ binary( IROp::eAdd, binary( IROp::eMultiply, hole, number( kEyeTexturePupil ) ), binary( IROp::eMultiply, ring, number( 1.0f - kEyeTexturePupil ) ) ) };
        const auto inside{ binary( IROp::eAdd, middle, binary( IROp::eMultiply, direction, binary( IROp::eMultiply, textured, irisRadius ) ) ) };
        const auto place{ ternary( IROp::eLerp, uv, inside, binary( IROp::eStep, across, one ) ) };

        // A drawn iris, for eyes without a texture: fibers run from the pupil outwards.
        const auto fiberPlace{ binary( IROp::eAppend, binary( IROp::eMultiply, direction, number( kEyeFibers ) ), binary( IROp::eMultiply, ring, number( kEyeFiberLength ) ) ) };
        const auto noise{ builder.Emit( IROp::eMaterialXFractal, eastl::array{ fiberPlace, number( 2.0f ), number( kHalf ) }, PackMaterialXNoise( 3, 1, false, kEyeFiberOctaves ) ) };
        const auto fibers{ binary( IROp::eAdd, one, binary( IROp::eMultiply, noise, number( kEyeFiberContrast ) ) ) };
        const auto gradient{ ternary( IROp::eLerp, number( 1.0f + kEyeIrisGradient ), number( 1.0f - kEyeIrisGradient ), ring ) };
        const auto drawn{ binary( IROp::eMultiply, irisColor, binary( IROp::eMultiply, binary( IROp::eMaximum, fibers, number( 0.0f ) ), gradient ) ) };
        const auto pupiled{ binary( IROp::eMultiply, drawn, unary( IROp::eOneMinus, pupil ) ) };

        // The dark ring lies where cornea and white overlap: 1 in the middle of it.
        const auto off{ unary( IROp::eSaturate, binary( IROp::eDivide, unary( IROp::eAbsolute, binary( IROp::eSubtract, across, edge ) ), binary( IROp::eMaximum, limbusWidth, number( 1e-3f ) ) ) ) };
        const auto limbus{ unary( IROp::eOneMinus, binary( IROp::eMultiply, limbusDarkness, unary( IROp::eOneMinus, ternary( IROp::eSmoothStep, number( 0.0f ), one, off ) ) ) ) };

        const auto color{ binary( IROp::eMultiply, ternary( IROp::eLerp, scleraColor, pupiled, iris ), limbus ) };
        context.mOutputs.push_back( builder.Convert( color, T::eColor ) );
        context.mOutputs.push_back( place );
        context.mOutputs.push_back( iris );
        context.mOutputs.push_back( pupil );
        context.mOutputs.push_back( limbus );

        // Where the iris faces: along the gaze, from which the eyeball's own normal turns away toward the rim.
        const auto turned{ binary( IROp::eMultiply, binary( IROp::eDivide, surface, irisRadius ), binary( IROp::eMultiply, iris, number( -kEyeRimSine ) ) ) };
        const auto forward{ binary( IROp::ePower, unary( IROp::eSaturate, unary( IROp::eOneMinus, binary( IROp::eDot, turned, turned ) ) ), number( kHalf ) ) };
        const auto toWorld{ static_cast<core::u32>( MaterialSpace::eTangent ) << 8u | static_cast<core::u32>( MaterialSpace::eWorld ) };
        const auto gaze{ builder.Emit( IROp::eTransform, eastl::array{ binary( IROp::eAppend, turned, forward ) }, toWorld ) };
        context.mOutputs.push_back( unary( IROp::eNormalize, gaze ) );
    }

    // The emission luminance pin is in nits; the closure carries shader units, as the material
    // record's radiance does ( kPhotometricScale: 10,000 nits read as 1 ).
    static auto EmitOpenPbr( NodeEmitContext &context ) -> void {
        auto &builder{ context.mBuilder };
        const auto &in{ context.mInputs };
        const auto closure{ builder.Emit( IROp::eOpenPbr, in.first( kOpenPbrSurfaceFixedPins ) ) };
        eastl::fixed_vector<IRValue, kMaxIRExtra, false> extra{ in.begin() + kOpenPbrSurfaceFixedPins, in.end() };

        for ( core::usize pin{ kOpenPbrSurfaceFixedPins }; pin < kOpenPbrSurfacePins.size(); ++pin ) {
            if ( kOpenPbrSurfacePins[pin].mName == kOpenPbrEmissionLuminancePin ) {
                auto &luminance{ extra[pin - kOpenPbrSurfaceFixedPins] };
                luminance = builder.Emit( IROp::eMultiply, eastl::array{ luminance, builder.Constant( Value::Float( renderer::kPhotometricScale ) ) } );
            }
        }

        builder.AttachExtra( closure, extra );
        context.mOutputs.push_back( closure );
    }

    template<eastl::string_view const &Output>
    static auto EmitOutput( NodeEmitContext &context ) -> void {
        context.mBuilder.AddOutput( Output, context.mInputs[0] );
    }

    static constexpr eastl::string_view kSurfaceOutput{ "Surface" };
    static constexpr eastl::string_view kVolumeOutput{ "Volume" };
    static constexpr eastl::string_view kColorOutput{ "Color" };
    static constexpr eastl::string_view kOpacityOutput{ "Opacity" };

    static auto EmitColorOutput( NodeEmitContext &context ) -> void {
        context.mBuilder.AddOutput( kColorOutput, context.mInputs[0] );
        context.mBuilder.AddOutput( kOpacityOutput, context.mInputs[1] );
    }

    static auto EmitVideoOutput( NodeEmitContext &context ) -> void {
        context.mBuilder.AddOutput( kVideoTintOutput, context.mInputs[0] );
        context.mBuilder.AddOutput( kVideoLuminanceOutput, context.mInputs[1] );
    }

    // Shown on an unlinked Video Output; unlinked pins keep the material's own settings.
    static constexpr core::f32 kDefaultVideoLuminance{ 200.0f };

    MKT_NODISCARD static auto Binary( eastl::string_view type, eastl::string_view label, NodeEmitter emit, core::f32 b = 0.0f ) -> NodeDescriptor {
        return { type, label, C::eMath, kAllDomains, { Number( "A" ), Number( "B", b ) }, { Out( "Result" ) }, emit };
    }

    MKT_NODISCARD static auto Unary( eastl::string_view type, eastl::string_view label, NodeEmitter emit ) -> NodeDescriptor {
        return { type, label, C::eMath, kAllDomains, { Number( "Value" ) }, { Out( "Result" ) }, emit };
    }

    MKT_NODISCARD static auto InputNode( eastl::string_view type, eastl::string_view label, ValueType output, NodeEmitter emit,
        DomainMask domains = kAllDomains ) -> NodeDescriptor {
        return { type, label, C::eInput, domains, {}, { Out( label, output ) }, emit };
    }

    NodeLibrary::NodeLibrary() {
        mNodes = {
            // Inputs ( mOption on UV: the set )
            InputNode( "Input.UV", "UV", T::eFloat2, &EmitUV ),
            InputNode( "Input.WorldPosition", "World Position", T::eFloat3, &EmitInput<I::eWorldPosition> ),
            InputNode( "Input.WorldNormal", "World Normal", T::eFloat3, &EmitInput<I::eWorldNormal>, kGeometry ),
            // The instance's own frame ( MaterialX's default space ): patterns stay on a moving object.
            InputNode( "Input.ObjectPosition", "Object Position", T::eFloat3, &EmitInput<I::eObjectPosition>, kGeometry ),
            InputNode( "Input.ObjectNormal", "Object Normal", T::eFloat3, &EmitInput<I::eObjectNormal>, kGeometry ),
            InputNode( "Input.Tangent", "Tangent", T::eFloat3, &EmitInput<I::eTangent>, kShaded ),
            InputNode( "Input.VertexColor", "Vertex Color", T::eColor, &EmitInput<I::eVertexColor>, kShaded ),
            InputNode( "Input.CameraVector", "Camera Vector", T::eFloat3, &EmitInput<I::eCameraVector> ),
            InputNode( "Input.Time", "Time", T::eFloat, &EmitInput<I::eTime> ),
            InputNode( "Input.StrandPosition", "Strand Position", T::eFloat, &EmitInput<I::eStrandPosition>, kShaded ),
            InputNode( "Input.StrandRandom", "Strand Random", T::eFloat, &EmitInput<I::eStrandRandom>, kShaded ),
            InputNode( "Input.StrandLength", "Strand Length", T::eFloat, &EmitInput<I::eStrandLength>, kShaded ),
            InputNode( "Input.ScreenPosition", "Screen Position", T::eFloat2, &EmitInput<I::eScreenPosition> ),
            InputNode( "Input.SceneColor", "Scene Color", T::eColor, &EmitInput<I::eSceneColor>, kPostProcess ),
            InputNode( "Input.SceneDepth", "Scene Depth", T::eFloat, &EmitInput<I::eSceneDepth>, kPostProcess ),
            InputNode( "Input.SceneNormal", "Scene Normal", T::eFloat3, &EmitInput<I::eSceneNormal>, kPostProcess ),
            InputNode( "Input.ParticleColor", "Particle Color", T::eColor, &EmitInput<I::eParticleColor>, kParticle ),
            InputNode( "Input.ParticleAge", "Particle Age", T::eFloat, &EmitInput<I::eParticleAge>, kParticle ),
            InputNode( "Input.Density", "Density", T::eFloat, &EmitInput<I::eDensity>, kVolume ),
            InputNode( "Input.Height", "Height", T::eFloat, &EmitInput<I::eHeight>, kTerrain ),

            // Constants ( mValue )
            { "Constant.Bool", "Bool", C::eConstant, kAllDomains, {}, { Out( "Value", T::eBool ) }, &EmitConstant<T::eBool> },
            { "Constant.Int", "Int", C::eConstant, kAllDomains, {}, { Out( "Value", T::eInt ) }, &EmitConstant<T::eInt> },
            { "Constant.Float", "Float", C::eConstant, kAllDomains, {}, { Out( "Value", T::eFloat ) }, &EmitConstant<T::eFloat> },
            { "Constant.Float2", "Float2", C::eConstant, kAllDomains, {}, { Out( "Value", T::eFloat2 ) }, &EmitConstant<T::eFloat2> },
            { "Constant.Float3", "Float3", C::eConstant, kAllDomains, {}, { Out( "Value", T::eFloat3 ) }, &EmitConstant<T::eFloat3> },
            { "Constant.Float4", "Float4", C::eConstant, kAllDomains, {}, { Out( "Value", T::eFloat4 ) }, &EmitConstant<T::eFloat4> },
            { "Constant.Color", "Color", C::eConstant, kAllDomains, {}, { Out( "Color", T::eColor ) }, &EmitConstant<T::eColor> },

            // Parameters ( mName, mGroup, mValue as the default ); instances override them
            { "Parameter.Scalar", "Scalar Parameter", C::eParameter, kAllDomains, {}, { Out( "Value", T::eFloat ) }, &EmitParameter<T::eFloat> },
            { "Parameter.Vector", "Vector Parameter", C::eParameter, kAllDomains, {}, { Out( "Value", T::eFloat4 ) }, &EmitParameter<T::eFloat4> },
            { "Parameter.Color", "Color Parameter", C::eParameter, kAllDomains, {}, { Out( "Color", T::eColor ) }, &EmitParameter<T::eColor> },
            { "Parameter.Texture2D", "Texture Parameter", C::eParameter, kAllDomains, {}, { Out( "Texture", T::eTexture2D ) }, &EmitParameter<T::eTexture2D> },
            { "Parameter.TextureCube", "Cube Texture Parameter", C::eParameter, kAllDomains, {}, { Out( "Texture", T::eTextureCube ) }, &EmitParameter<T::eTextureCube> },
            { kCollectionScalarNode, "Collection Scalar", C::eParameter, kAllDomains, {}, { Out( "Value", T::eFloat ) }, &EmitCollection<T::eFloat> },
            { kCollectionVectorNode, "Collection Vector", C::eParameter, kAllDomains, {}, { Out( "Value", T::eFloat4 ) }, &EmitCollection<T::eFloat4> },
            { kStaticSwitchNode, "Static Switch", C::eParameter, kAllDomains, { Number( "True" ), Number( "False" ) }, { Out( "Result" ) }, nullptr },

            // Math
            Binary( "Math.Add", "Add", &EmitOp<IROp::eAdd> ),
            Binary( "Math.Subtract", "Subtract", &EmitOp<IROp::eSubtract> ),
            Binary( "Math.Multiply", "Multiply", &EmitOp<IROp::eMultiply>, 1.0f ),
            Binary( "Math.Divide", "Divide", &EmitOp<IROp::eDivide>, 1.0f ),
            Binary( "Math.Power", "Power", &EmitOp<IROp::ePower>, 1.0f ),
            Binary( "Math.Minimum", "Minimum", &EmitOp<IROp::eMinimum> ),
            Binary( "Math.Maximum", "Maximum", &EmitOp<IROp::eMaximum> ),
            Unary( "Math.Absolute", "Absolute", &EmitOp<IROp::eAbsolute> ),
            Unary( "Math.Floor", "Floor", &EmitOp<IROp::eFloor> ),
            Unary( "Math.Fraction", "Fraction", &EmitOp<IROp::eFraction> ),
            Unary( "Math.Saturate", "Saturate", &EmitOp<IROp::eSaturate> ),
            Unary( "Math.OneMinus", "One Minus", &EmitOp<IROp::eOneMinus> ),
            Unary( "Math.Sine", "Sine", &EmitOp<IROp::eSine> ),
            Unary( "Math.Cosine", "Cosine", &EmitOp<IROp::eCosine> ),
            { "Math.Clamp", "Clamp", C::eMath, kAllDomains, { Number( "Value" ), Number( "Minimum" ), Number( "Maximum", 1.0f ) }, { Out( "Result" ) }, &EmitOp<IROp::eClamp> },
            { "Math.Lerp", "Lerp", C::eMath, kAllDomains, { Number( "A" ), Number( "B", 1.0f ), Number( "Alpha", kHalf ) }, { Out( "Result" ) }, &EmitOp<IROp::eLerp> },
            { "Math.Step", "Step", C::eMath, kAllDomains, { Number( "Edge", kHalf ), Number( "Value" ) }, { Out( "Result" ) }, &EmitOp<IROp::eStep> },
            { "Math.SmoothStep", "Smooth Step", C::eMath, kAllDomains, { Number( "Edge 0" ), Number( "Edge 1", 1.0f ), Number( "Value" ) }, { Out( "Result" ) }, &EmitOp<IROp::eSmoothStep> },
            { "Math.Remap", "Remap", C::eMath, kAllDomains,
                { Number( "Value" ), Number( "From Min" ), Number( "From Max", 1.0f ), Number( "To Min" ), Number( "To Max", 1.0f ) }, { Out( "Result" ) }, &EmitRemap },
            { "Math.Select", "Select", C::eMath, kAllDomains, { Pin( "Condition", T::eFloat ), Number( "True", 1.0f ), Number( "False" ) }, { Out( "Result" ) }, &EmitOp<IROp::eSelect> },

            // Vector ( Swizzle: mName is the mask; Transform: mOption is from << 8 | to )
            { "Vector.Dot", "Dot", C::eVector, kAllDomains, { Number( "A" ), Number( "B" ) }, { Out( "Result", T::eFloat ) }, &EmitOp<IROp::eDot> },
            { "Vector.Cross", "Cross", C::eVector, kAllDomains, { Pin( "A", T::eFloat3 ), Pin( "B", T::eFloat3 ) }, { Out( "Result", T::eFloat3 ) }, &EmitOp<IROp::eCross> },
            { "Vector.Normalize", "Normalize", C::eVector, kAllDomains, { Number( "Vector" ) }, { Out( "Result" ) }, &EmitOp<IROp::eNormalize> },
            { "Vector.Length", "Length", C::eVector, kAllDomains, { Number( "Vector" ) }, { Out( "Result", T::eFloat ) }, &EmitOp<IROp::eLength> },
            { "Vector.Split", "Split", C::eVector, kAllDomains, { Number( "Vector" ) },
                { Out( "X", T::eFloat ), Out( "Y", T::eFloat ), Out( "Z", T::eFloat ), Out( "W", T::eFloat ) }, &EmitSplit },
            { "Vector.Append", "Append", C::eVector, kAllDomains, { Number( "A" ), Number( "B" ) }, { Out( "Result" ) }, &EmitOp<IROp::eAppend> },
            { "Vector.Swizzle", "Swizzle", C::eVector, kAllDomains, { Number( "Vector" ) }, { Out( "Result" ) }, &EmitSwizzle },
            { "Vector.Transform", "Transform", C::eVector, kAllDomains, { Pin( "Vector", T::eFloat3 ) }, { Out( "Result", T::eFloat3 ) }, &EmitTransform },

            // Colour: hue in turns, saturation and value ( MaterialX's hsvtorgb and rgbtohsv )
            { "Color.HSVToRGB", "HSV to RGB", C::eVector, kAllDomains, { Pin( "HSV", T::eFloat3 ) }, { Out( "RGB", T::eFloat3 ) }, &EmitOp<IROp::eHsvToRgb> },
            { "Color.RGBToHSV", "RGB to HSV", C::eVector, kAllDomains, { Pin( "RGB", T::eFloat3 ) }, { Out( "HSV", T::eFloat3 ) }, &EmitOp<IROp::eRgbToHsv> },

            // Textures ( an unlinked Texture pin samples its default asset )
            { "Texture.Sample2D", "Sample Texture", C::eTexture, kAllDomains,
                { Pin( "Texture", T::eTexture2D ), FromInput( "UV", T::eFloat2, I::eUV0 ) },
                { Out( "Color", T::eColor ), Out( "RGB", T::eFloat3 ), Out( "Alpha", T::eFloat ) }, &EmitSample2D },
            { "Texture.SampleCube", "Sample Cube Texture", C::eTexture, kAllDomains,
                { Pin( "Texture", T::eTextureCube ), FromInput( "Direction", T::eFloat3, I::eWorldNormal ) },
                { Out( "Color", T::eColor ), Out( "RGB", T::eFloat3 ) }, &EmitSampleCube },
            // Blender's Normal Map: a sampled tangent-space normal ( 0..1 encoded ) to a world normal.
            { "Vector.NormalMap", "Normal Map", C::eVector, kShaded,
                { Pin( "Color", T::eFloat3, Value::Vector( 3, kFlatNormal ) ), Pin( "Strength", T::eFloat, Value::Float( 1.0f ) ) },
                { Out( "Normal", T::eFloat3 ) }, &EmitOp<IROp::eNormalMap> },

            // Procedural
            { "Procedural.Noise", "Noise", C::eProcedural, kAllDomains,
                { FromInput( "Position", T::eFloat3, I::eWorldPosition ), Pin( "Scale", T::eFloat, Value::Float( 1.0f ) ) }, { Out( "Value", T::eFloat ) }, &EmitOp<IROp::eNoise> },
            { "Procedural.Voronoi", "Voronoi", C::eProcedural, kAllDomains,
                { FromInput( "Position", T::eFloat3, I::eWorldPosition ), Pin( "Scale", T::eFloat, Value::Float( 1.0f ) ) }, { Out( "Distance", T::eFloat ) }, &EmitOp<IROp::eVoronoi> },

            // MaterialX's noise library, matching other MaterialX renderers ( MaterialXNoise_Helpers.slang ).
            // Perlin and fractal noise lie around zero; cell noise in [0, 1); Worley gives the distances
            // to the nearest three feature points ( F1, F2, F3 ).
            { "Procedural.PerlinNoise", "Perlin Noise", C::eProcedural, kAllDomains,
                { FromInput( "Position", T::eFloat3, I::eWorldPosition ) },
                { Out( "Value", T::eFloat ), Out( "Vector", T::eFloat3 ) }, &EmitMaterialXNoise<IROp::eMaterialXNoise> },
            { "Procedural.FractalNoise", "Fractal Noise", C::eProcedural, kAllDomains,
                { FromInput( "Position", T::eFloat3, I::eWorldPosition ), Pin( "Lacunarity", T::eFloat, Value::Float( 2.0f ) ),
                    Pin( "Diminish", T::eFloat, Value::Float( kHalf ) ) },
                { Out( "Value", T::eFloat ), Out( "Vector", T::eFloat3 ) }, &EmitMaterialXNoise<IROp::eMaterialXFractal> },
            { "Procedural.CellNoise", "Cell Noise", C::eProcedural, kAllDomains,
                { FromInput( "Position", T::eFloat3, I::eWorldPosition ) },
                { Out( "Value", T::eFloat ), Out( "Vector", T::eFloat3 ) }, &EmitMaterialXNoise<IROp::eMaterialXCellNoise> },
            { "Procedural.WorleyNoise", "Worley Noise", C::eProcedural, kAllDomains,
                { FromInput( "Position", T::eFloat3, I::eWorldPosition ), Pin( "Jitter", T::eFloat, Value::Float( 1.0f ) ) },
                { Out( "Distance", T::eFloat ), Out( "Distances", T::eFloat3 ) }, &EmitMaterialXNoise<IROp::eMaterialXWorley> },

            { "Procedural.ColorRamp", "Color Ramp", C::eProcedural, kAllDomains,
                { Pin( "Factor", T::eFloat, Value::Float( kHalf ) ) }, { Out( "Color", T::eColor ), Out( "Alpha", T::eFloat ) }, &EmitColorRampAlpha },

            // UV, Iris, Pupil and Limbus are for eyes with textures of their own; Color is a drawn eye. Iris and Normal
            // go to the surface's Iris Weight and Geometry Normal, so that light reaches the iris through the cornea.
            { kEyeNode, "Eye", C::eProcedural, kShaded,
                {
                    FromInput( "UV", T::eFloat2, I::eUV0 ),
                    Pin( "Sclera Color", T::eColor, Value::Color( kScleraColor ) ),
                    Pin( "Iris Color", T::eColor, Value::Color( kIrisColor ) ),
                    Pin( "Iris Radius", T::eFloat, Value::Float( 0.15f ) ),
                    Pin( "Pupil Size", T::eFloat, Value::Float( 0.35f ) ),
                    Pin( "Iris Depth", T::eFloat, Value::Float( 0.5f ) ),
                    Pin( "Limbus Width", T::eFloat, Value::Float( 0.12f ) ),
                    Pin( "Limbus Darkness", T::eFloat, Value::Float( 0.7f ) ),
                },
                { Out( kEyeColorPin, T::eColor ), Out( "UV", T::eFloat2 ), Out( kEyeIrisPin, T::eFloat ), Out( "Pupil", T::eFloat ), Out( "Limbus", T::eFloat ), Out( kEyeNormalPin, T::eFloat3 ) }, &EmitEye },

            // Shaders ( closures )
            // Pins in kOpenPbrSurfacePins' order. Linked, a pin overrides the material's own value;
            // unlinked, the material decides.
            { kOpenPbrSurfaceNode, "OpenPBR Surface", C::eShader, kShaded,
                {
                    Pin( kOpenPbrBaseColorPin, T::eColor, Value::Color( kDefaultBaseColor ) ),
                    Pin( kOpenPbrBaseMetalnessPin, T::eFloat ),
                    Pin( kOpenPbrSpecularRoughnessPin, T::eFloat, Value::Float( kDefaultRoughness ) ),
                    FromInput( kOpenPbrGeometryNormalPin, T::eFloat3, I::eWorldNormal ),
                    Pin( kOpenPbrEmissionColorPin, T::eColor, Value::Color( core::float4{ 1.0f } ) ),
                    Pin( kOpenPbrEmissionLuminancePin, T::eFloat ),
                    Pin( kOpenPbrGeometryOpacityPin, T::eFloat, Value::Float( 1.0f ) ),
                    Pin( kOpenPbrSpecularWeightPin, T::eFloat, Value::Float( 1.0f ) ),
                    Pin( kOpenPbrCoatWeightPin, T::eFloat ),
                    Pin( kOpenPbrCoatRoughnessPin, T::eFloat ),
                    Pin( kOpenPbrFuzzWeightPin, T::eFloat ),
                    Pin( kOpenPbrFuzzColorPin, T::eColor, Value::Color( core::float4{ 1.0f } ) ),
                    Pin( kOpenPbrTransmissionWeightPin, T::eFloat ),
                    Pin( kOpenPbrSubsurfaceWeightPin, T::eFloat ),
                    Pin( kOpenPbrThinFilmWeightPin, T::eFloat ),
                    Pin( kOpenPbrIrisWeightPin, T::eFloat ),
                },
                { Out( kOpenPbrSurfaceOutput, T::eClosure ) }, &EmitOpenPbr },
            { "Shader.Emission", "Emission", C::eShader, kShaded,
                { Pin( "Color", T::eColor, Value::Color( core::float4{ 1.0f } ) ), Pin( "Strength", T::eFloat, Value::Float( 1.0f ) ) },
                { Out( "Emission", T::eClosure ) }, &EmitOp<IROp::eEmission> },
            { "Shader.Volume", "Volume", C::eShader, kVolume,
                { Pin( "Color", T::eColor, Value::Color( core::float4{ 1.0f } ) ), Pin( "Density", T::eFloat, Value::Float( 1.0f ) ) },
                { Out( "Volume", T::eClosure ) }, &EmitOp<IROp::eVolume> },
            { "Shader.Mix", "Mix Shader", C::eShader, kShaded | kVolume,
                { Pin( "A", T::eClosure ), Pin( "B", T::eClosure ), Pin( "Factor", T::eFloat, Value::Float( kHalf ) ) },
                { Out( "Shader", T::eClosure ) }, &EmitOp<IROp::eMixClosure> },
            { "Shader.Add", "Add Shader", C::eShader, kShaded | kVolume,
                { Pin( "A", T::eClosure ), Pin( "B", T::eClosure ) }, { Out( "Shader", T::eClosure ) }, &EmitOp<IROp::eAddClosure> },

            // Utility
            { kFresnelNode, "Fresnel", C::eUtility, kShaded | kParticle,
                { Pin( kFresnelExponentPin, T::eFloat, Value::Float( 5.0f ) ), Pin( kFresnelBasePin, T::eFloat ), FromInput( kFresnelNormalPin, T::eFloat3, I::eWorldNormal ) },
                { Out( "Result", T::eFloat ) }, &EmitFresnel },
            { kRerouteNode, "Reroute", C::eUtility, kAllDomains, { Number( "In" ) }, { Out( "Out" ) }, &EmitIdentity },

            // Functions: their pins come from the function's group interface.
            { kFunctionCallNode, "Function", C::eFunction, kAllDomains, {}, {}, nullptr },
            { kGroupInputNode, "Group Input", C::eFunction, kAllDomains, {}, {}, nullptr },
            { kGroupOutputNode, "Group Output", C::eFunction, kAllDomains, {}, {}, nullptr },

            // Outputs: one per domain; their inputs are the domain's contract.
            { "Output.Surface", "Surface Output", C::eOutput, kShaded, { Pin( kSurfaceOutput, T::eClosure ) }, {}, &EmitOutput<kSurfaceOutput> },
            { "Output.Volume", "Volume Output", C::eOutput, kVolume, { Pin( kVolumeOutput, T::eClosure ) }, {}, &EmitOutput<kVolumeOutput> },
            { "Output.Color", "Color Output", C::eOutput, kColored,
                { Pin( kColorOutput, T::eColor, Value::Color( { 0.0f, 0.0f, 0.0f, 1.0f } ) ), Pin( kOpacityOutput, T::eFloat, Value::Float( 1.0f ) ) }, {}, &EmitColorOutput },
            { "Output.Video", "Video Output", C::eOutput, kVideo,
                { Pin( kVideoTintOutput, T::eColor, Value::Color( { 1.0f, 1.0f, 1.0f, 1.0f } ) ), Pin( kVideoLuminanceOutput, T::eFloat, Value::Float( kDefaultVideoLuminance ) ) }, {}, &EmitVideoOutput },
        };
    }

    auto NodeLibrary::Get() -> const NodeLibrary & {
        static const NodeLibrary library{};
        return library;
    }

    auto NodeLibrary::Find( eastl::string_view type ) const -> const NodeDescriptor * {
        const auto found{ eastl::find_if( mNodes.begin(), mNodes.end(), [type]( const NodeDescriptor &node ) {
            return node.mType == type;
        } ) };

        return found != mNodes.end() ? &*found : nullptr;
    }

    auto NodeLibrary::GetOutputNode( MaterialDomain domain ) -> eastl::string_view {
        switch ( domain ) {
            case MaterialDomain::eSurface:
            case MaterialDomain::eTerrain:
                return "Output.Surface";
            case MaterialDomain::eVolume:
                return "Output.Volume";
            case MaterialDomain::eVideo:
                return "Output.Video";
            default:
                return "Output.Color";
        }
    }
}// namespace mikoto::material::graph
