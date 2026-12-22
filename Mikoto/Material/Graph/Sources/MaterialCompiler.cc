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

#include <Core/Profiler.hh>

#include <Material/Graph/MaterialCompiler.hh>

namespace mikoto::material::graph {
    // Deeper function nesting than this is treated as runaway recursion.
    static constexpr core::usize kMaxFunctionDepth{ 32 };

    /** Evaluates one document: the material, or a function body at one call site. */
    class Evaluator {
    public:
        Evaluator( IRBuilder &builder, const CompileOptions &options, const MaterialDocument &document, MaterialDomain domain,
            eastl::vector<eastl::string> &callStack, eastl::span<const IRValue> groupInputs = {} )
            : mBuilder{ builder }, mOptions{ options }, mDocument{ document }, mDomain{ domain }, mCallStack{ callStack },
              mGroupInputs{ groupInputs.begin(), groupInputs.end() } {
        }

        /** The value of one output pin of a node. */
        MKT_NODISCARD auto Evaluate( NodeID id, eastl::string_view pin ) -> IRValue {
            const auto *node{ mDocument.FindNode( id ) };

            if ( !node ) {
                return kInvalidIRValue;
            }

            const auto outputs{ mDocument.GetOutputs( *node ) };
            const auto index{ FindIndex( outputs, pin ) };
            const auto &values{ EvaluateNode( *node ) };

            if ( index >= values.size() ) {
                Report( id, eastl::string{ "Output '" } + eastl::string{ pin } + "' does not exist." );
                return kInvalidIRValue;
            }

            return values[index];
        }

        /** The values feeding a node's inputs, converted to the pins' types. */
        MKT_NODISCARD auto EvaluateInputs( const GraphNode &node ) -> eastl::vector<IRValue> {
            eastl::vector<IRValue> values{};

            for ( const auto &pin: mDocument.GetInputs( node ) ) {
                values.push_back( EvaluateInput( node, pin ) );
            }

            return values;
        }

    private:
        // [Internal usage]
        auto Report( NodeID node, eastl::string_view message ) -> void {
            mBuilder.SetSource( node );
            mBuilder.Error( message );
        }

        MKT_NODISCARD auto EvaluateInput( const GraphNode &node, const PinInfo &pin ) -> IRValue {
            IRValue value{ kInvalidIRValue };

            if ( const auto *link{ mDocument.FindLinkTo( node.mID, pin.mName ) } ) {
                value = Evaluate( link->mFromNode, link->mFromPin );
            }
            else if ( pin.mDefaultInput ) {
                mBuilder.SetSource( node.mID );
                value = mBuilder.Input( *pin.mDefaultInput );
            }
            else {
                const auto constant{ mDocument.GetInputValue( node, pin ) };
                mBuilder.SetSource( node.mID );

                if ( pin.mType == ValueType::eClosure ) {
                    Report( node.mID, eastl::string{ "'" } + eastl::string{ pin.mName } + "' needs a shader." );
                    return kInvalidIRValue;
                }

                if ( IsTexture( pin.mType ) ) {
                    if ( constant.mTexture.GetPath().empty() ) {
                        Report( node.mID, eastl::string{ "'" } + eastl::string{ pin.mName } + "' has no texture." );
                        return kInvalidIRValue;
                    }

                    return mBuilder.Texture( constant );
                }

                value = mBuilder.Constant( constant );
            }

            mBuilder.SetSource( node.mID );
            return pin.mType == ValueType::eNone ? value : mBuilder.Convert( value, pin.mType );
        }

        MKT_NODISCARD auto EvaluateNode( const GraphNode &node ) -> const eastl::vector<IRValue> & {
            if ( const auto done{ mValues.find( node.mID ) }; done != mValues.end() ) {
                return done->second;
            }

            // Documents reject cycles, but hand-edited files may still contain one.
            if ( eastl::find( mVisiting.begin(), mVisiting.end(), node.mID ) != mVisiting.end() ) {
                Report( node.mID, "The graph has a cycle through this node." );
                return mValues[node.mID];
            }

            mVisiting.push_back( node.mID );
            auto values{ Compute( node ) };
            mVisiting.pop_back();

            return mValues[node.mID] = eastl::move( values );
        }

        MKT_NODISCARD auto Compute( const GraphNode &node ) -> eastl::vector<IRValue> {
            const auto *descriptor{ NodeLibrary::Get().Find( node.mType ) };

            if ( !descriptor ) {
                Report( node.mID, eastl::string{ "Unknown node type '" } + node.mType + "'." );
                return {};
            }

            if ( !( descriptor->mDomains & DomainBit( mDomain ) ) ) {
                Report( node.mID, eastl::string{ descriptor->mLabel } + " is not available in " + eastl::string{ GetDomainName( mDomain ) } + " materials." );
                return {};
            }

            if ( node.mType == kGroupInputNode ) {
                return mGroupInputs;
            }

            if ( node.mType == kStaticSwitchNode ) {
                return { EvaluateStaticSwitch( node ) };
            }

            if ( node.mType == kFunctionCallNode ) {
                return CallFunction( node );
            }

            if ( !descriptor->mEmit ) {
                return {};
            }

            const auto inputs{ EvaluateInputs( node ) };
            mBuilder.SetSource( node.mID );

            NodeEmitContext context{ .mBuilder = mBuilder, .mSettings = node.mSettings, .mInputs = inputs };
            descriptor->mEmit( context );

            return { context.mOutputs.begin(), context.mOutputs.end() };
        }

        MKT_NODISCARD auto EvaluateStaticSwitch( const GraphNode &node ) -> IRValue {
            const auto &settings{ node.mSettings };
            const auto overridden{ mOptions.mStaticSwitches.find( settings.mName ) };
            const bool enabled{ overridden != mOptions.mStaticSwitches.end() ? overridden->second : settings.mValue.mBoolean };

            // Only the chosen branch is compiled.
            const auto inputs{ mDocument.GetInputs( node ) };
            return EvaluateInput( node, inputs[enabled ? 0 : 1] );
        }

        MKT_NODISCARD auto CallFunction( const GraphNode &node ) -> eastl::vector<IRValue> {
            const auto &path{ node.mSettings.mName };
            const auto *function{ mOptions.mFunctions ? mOptions.mFunctions( path ) : nullptr };

            if ( !function || !function->IsFunction() ) {
                Report( node.mID, eastl::string{ "Cannot load the material function '" } + path + "'." );
                return {};
            }

            if ( eastl::find( mCallStack.begin(), mCallStack.end(), path ) != mCallStack.end() || mCallStack.size() >= kMaxFunctionDepth ) {
                Report( node.mID, eastl::string{ "The material function '" } + path + "' calls itself." );
                return {};
            }

            if ( !( node.mInterface == function->GetInterface() ) ) {
                Report( node.mID, "The function's inputs or outputs changed; refresh the node." );
                return {};
            }

            const auto *output{ function->FindOutputNode() };

            if ( !output ) {
                Report( node.mID, eastl::string{ "The material function '" } + path + "' has no Group Output." );
                return {};
            }

            const auto arguments{ EvaluateInputs( node ) };

            mCallStack.push_back( path );
            Evaluator body{ mBuilder, mOptions, *function, mDomain, mCallStack, arguments };
            auto results{ body.EvaluateInputs( *output ) };
            mCallStack.pop_back();

            return results;
        }

        MKT_NODISCARD static auto FindIndex( const eastl::vector<PinInfo> &pins, eastl::string_view name ) -> core::usize {
            const auto found{ eastl::find_if( pins.begin(), pins.end(), [name]( const PinInfo &pin ) {
                return pin.mName == name;
            } ) };

            return core::as<core::usize>( found - pins.begin() );
        }

    private:
        IRBuilder &mBuilder;
        const CompileOptions &mOptions;
        const MaterialDocument &mDocument;
        MaterialDomain mDomain{};
        eastl::vector<eastl::string> &mCallStack;
        eastl::vector<IRValue> mGroupInputs{};

        ankerl::unordered_dense::map<NodeID, eastl::vector<IRValue>> mValues{};
        eastl::vector<NodeID> mVisiting{};
    };

    // A function body, fed with its interface defaults, as the editor shows it.
    static auto CheckFunction( IRBuilder &builder, const CompileOptions &options, const MaterialDocument &document, eastl::vector<eastl::string> &callStack ) -> void {
        const auto *output{ document.FindOutputNode() };

        if ( !output ) {
            builder.Error( "The material function has no Group Output." );
            return;
        }

        eastl::vector<IRValue> inputs{};

        for ( const auto &pin: document.GetInterface().mInputs ) {
            auto value{ pin.mDefault.Convert( pin.mType ) };
            value.mType = pin.mType;
            inputs.push_back( IsTexture( pin.mType ) ? builder.Texture( value ) : builder.Constant( value ) );
        }

        Evaluator body{ builder, options, document, document.GetDomain(), callStack, inputs };
        ( void )body.EvaluateInputs( *output );
    }

    auto Compile( const MaterialDocument &document, const CompileOptions &options ) -> CompileResult {
        MKT_BEGIN_PROFILER();

        IRBuilder builder{};
        eastl::vector<eastl::string> callStack{};
        Evaluator evaluator{ builder, options, document, document.GetDomain(), callStack };

        if ( document.IsFunction() ) {
            CheckFunction( builder, options, document, callStack );
        }
        else if ( const auto *output{ document.FindOutputNode() } ) {
            const auto *descriptor{ NodeLibrary::Get().Find( output->mType ) };
            const auto inputs{ evaluator.EvaluateInputs( *output ) };

            builder.SetSource( output->mID );
            NodeEmitContext context{ .mBuilder = builder, .mSettings = output->mSettings, .mInputs = inputs };
            descriptor->mEmit( context );
        }
        else {
            builder.Error( eastl::string{ "The material has no " } + eastl::string{ NodeLibrary::GetOutputNode( document.GetDomain() ) } + " node." );
        }

        CompileResult result{};
        result.mDiagnostics = builder.GetDiagnostics();
        result.mIR = builder.Finish();
        return result;
    }

    auto CompileFunction( const MaterialDocument &document, const CompileOptions &options ) -> CompileResult {
        MKT_BEGIN_PROFILER();

        IRBuilder builder{};
        eastl::vector<eastl::string> callStack{};
        const auto *output{ document.IsFunction() ? document.FindOutputNode() : nullptr };

        if ( !output ) {
            builder.Error( "The material function has no Group Output." );
        }
        else {
            eastl::vector<IRValue> inputs{};

            for ( const auto &pin: document.GetInterface().mInputs ) {
                auto value{ pin.mDefault.Convert( pin.mType ) };
                value.mType = pin.mType;

                const IRParameter parameter{ .mName = pin.mName, .mDefault = value };
                inputs.push_back( IsTexture( pin.mType ) ? builder.TextureParameter( parameter ) : builder.Parameter( parameter ) );
            }

            Evaluator body{ builder, options, document, document.GetDomain(), callStack, inputs };
            const auto values{ body.EvaluateInputs( *output ) };
            const auto pins{ document.GetInputs( *output ) };

            for ( core::usize index{}; index < values.size() && index < pins.size(); ++index ) {
                if ( values[index] != kInvalidIRValue ) {
                    builder.AddOutput( pins[index].mName, values[index] );
                }
            }
        }

        CompileResult result{};
        result.mDiagnostics = builder.GetDiagnostics();
        result.mIR = builder.Finish();
        return result;
    }
}// namespace mikoto::material::graph
