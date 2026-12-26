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

#include <glm/glm.hpp>

#include <Animation/AnimationGraphInstance.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    // A trigger no transition goes by in this time is forgotten, so it doesn't go off much later.
    static constexpr f32 kTriggerSeconds{ 0.5f };

    AnimationGraphInstance::AnimationGraphInstance( eastl::shared_ptr<const AnimationGraph> graph, eastl::shared_ptr<CharacterClips> clips )
        : mGraph{ eastl::move( graph ) },
          mClips{ eastl::move( clips ) },
          mNodeWeights( mGraph->GetIDCount() ) {
        for ( const auto &parameter: mGraph->mParameters ) {
            mParameters.push_back( parameter.mDefault );
        }

        mTriggerCounts.resize( mParameters.size() );

        const auto *root{ mGraph->FindGraph( mGraph->mRoot ) };
        const auto *output{ root ? root->GetOutput() : nullptr };

        if ( output ) {
            mRoot = CreateAnimationNode( *this, *root, output->mInputs.front() );
        }

        mRunsRig = eastl::any_of( mGraph->mGraphs.begin(), mGraph->mGraphs.end(), []( const PoseGraph &poses ) {
            return eastl::any_of( poses.mNodes.begin(), poses.mNodes.end(), []( const PoseNode &node ) {
                return node.mType == PoseNodeType::eRig;
            } );
        } );
    }

    auto AnimationGraphInstance::Continue( const AnimationGraphInstance &previous ) -> void {
        for ( usize index{}; index < mParameters.size(); ++index ) {
            const auto &parameter{ mGraph->mParameters[index] };

            // One whose starting value was edited starts from there.
            if ( const auto *before{ previous.mGraph->FindParameter( parameter.mID ) }; before && before->mDefault == parameter.mDefault ) {
                mParameters[index] = previous.GetParameter( parameter.mID, parameter.mDefault );
            }
        }

        for ( const auto &[id, node]: mNodes ) {
            const auto found{ previous.mNodes.find( id ) };

            if ( found != previous.mNodes.end() && typeid( *found->second ) == typeid( *node ) ) {
                node->Continue( *found->second );
            }
        }
    }

    auto AnimationGraphInstance::Update( const f32 seconds, AnimationOutput &output ) -> void {
        mOutput = &output;
        mMachines.clear();
        eastl::fill( mNodeWeights.begin(), mNodeWeights.end(), 0.0f );

        if ( mRoot ) {
            mRoot->Update( *this, { .mSeconds = seconds } );
        }

        for ( usize index{}; index < mParameters.size(); ++index ) {
            if ( mGraph->mParameters[index].mType == GraphParameterType::eTrigger ) {
                mParameters[index] = glm::max( mParameters[index] - seconds / kTriggerSeconds, 0.0f );
            }
        }
    }

    auto AnimationGraphInstance::Evaluate( const PoseContext &context, const PoseView output ) -> void {
        CopyPose( GetRestPose( *context.mSkeleton.GetOzzSkeleton() ), output );

        if ( mRoot ) {
            mRoot->Evaluate( context, output );
        }
    }

    auto AnimationGraphInstance::SetParameter( const GraphID parameter, const f32 value ) -> void {
        if ( const auto *found{ mGraph->FindParameter( parameter ) } ) {
            const auto index{ static_cast<usize>( found - mGraph->mParameters.begin() ) };
            mParameters[index] = value;
            mTriggerCounts[index] += found->mType == GraphParameterType::eTrigger && value > 0.0f ? 1 : 0;
        }
    }

    auto AnimationGraphInstance::SetParameter( const eastl::string_view name, const f32 value ) -> bool {
        const auto *found{ mGraph->FindParameter( name ) };

        if ( !found ) {
            return false;
        }

        SetParameter( found->mID, value );
        return true;
    }

    auto AnimationGraphInstance::SetParameter( const eastl::string_view name, const f32 value, const f32 damping, const f32 seconds ) -> bool {
        const auto *now{ FindParameter( name ) };
        const auto share{ damping > 0.0f ? 1.0f - glm::exp( -seconds / damping ) : 1.0f };
        return now && SetParameter( name, glm::mix( *now, value, share ) );
    }

    auto AnimationGraphInstance::ConsumeTrigger( const GraphID parameter ) -> void {
        const auto *found{ mGraph->FindParameter( parameter ) };

        if ( found && found->mType == GraphParameterType::eTrigger ) {
            SetParameter( parameter, 0.0f );
        }
    }

    auto AnimationGraphInstance::GetParameter( const GraphID parameter, const f32 fallback ) const -> f32 {
        const auto *found{ parameter == kInvalidGraphID ? nullptr : mGraph->FindParameter( parameter ) };
        return found ? mParameters[static_cast<usize>( found - mGraph->mParameters.begin() )] : fallback;
    }

    auto AnimationGraphInstance::CaptureParameters() const -> eastl::vector<f32> {
        auto values{ mParameters };

        for ( usize index{}; index < values.size(); ++index ) {
            if ( mGraph->mParameters[index].mType == GraphParameterType::eTrigger ) {
                values[index] = static_cast<f32>( mTriggerCounts[index] );
            }
        }

        return values;
    }

    auto AnimationGraphInstance::FindParameter( const eastl::string_view name ) const -> const f32 * {
        const auto *found{ mGraph->FindParameter( name ) };
        return found ? &mParameters[static_cast<usize>( found - mGraph->mParameters.begin() )] : nullptr;
    }

    auto AnimationGraphInstance::GetGraph() const -> const eastl::shared_ptr<const AnimationGraph> & {
        return mGraph;
    }

    auto AnimationGraphInstance::GetMachines() const -> eastl::span<const MachineStatus> {
        return mMachines;
    }

    auto AnimationGraphInstance::GetNodeWeight( const GraphID node ) const -> f32 {
        return node < mNodeWeights.size() ? mNodeWeights[node] : 0.0f;
    }

    auto AnimationGraphInstance::KeepNode( const GraphID node, IAnimationNode &handle ) -> void {
        mNodes[node] = &handle;
    }

    auto AnimationGraphInstance::CountNode( const GraphID node, const f32 weight ) -> void {
        mNodeWeights[node] = glm::max( mNodeWeights[node], weight );
    }

    auto AnimationGraphInstance::Report( const MachineStatus &status ) -> void {
        mMachines.push_back( status );
    }

    auto AnimationGraphInstance::GetClips() -> CharacterClips & {
        return *mClips;
    }

    auto AnimationGraphInstance::GetOutput() -> AnimationOutput & {
        return *mOutput;
    }

    auto AnimationGraphInstance::RunsRig() const -> bool {
        return mRunsRig;
    }
}// namespace mikoto::animation
