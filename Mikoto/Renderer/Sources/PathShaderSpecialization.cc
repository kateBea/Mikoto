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

#include <chrono>
#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/RayTracing/PathShaderSpecialization.hh>

namespace mikoto::renderer {
    using namespace core;

    // The macro PathTracing_Constants.slang reads the feature set from.
    static constexpr eastl::string_view kFeaturesMacro{ "MKT_PATH_FEATURES" };

    auto PathShaderSpecialization::Attach( FrameGraph &graph, eastl::span<const FGPipelineHandle> pipelines ) -> void {
        mGraph = &graph;
        mPipelines.assign( pipelines.begin(), pipelines.end() );
        mVariants.clear();
        mBound = kPathFeaturesAll;
        mWanted = kPathFeaturesAll;
        mSettledFrames = 0;
    }

    auto PathShaderSpecialization::Update( u32 features, bool enabled ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mGraph ) {
            return;
        }

        // A variant without a feature the scene now uses would leave that feature out of the image.
        if ( ( features & ~mBound ) != 0 ) {
            Bind( kPathFeaturesAll, nullptr );
        }

        mSettledFrames = features == mFeatures ? eastl::min( mSettledFrames + 1, kSettleFrames ) : 0;
        mFeatures = features;
        mWanted = enabled ? features : kPathFeaturesAll;

        if ( mWanted == mBound ) {
            return;
        }

        if ( mWanted == kPathFeaturesAll ) {
            Bind( kPathFeaturesAll, nullptr );
            return;
        }

        if ( mSettledFrames < kSettleFrames ) {
            return;
        }

        auto &variant{ FindOrBuild( mWanted ) };

        if ( IsReady( variant ) ) {
            Bind( mWanted, &variant );
        }
    }

    auto PathShaderSpecialization::GetState() const -> PathShaderState {
        if ( mBound != kPathFeaturesAll ) {
            return PathShaderState::eSpecialized;
        }

        if ( mWanted == kPathFeaturesAll ) {
            return PathShaderState::eUniversal;
        }

        const auto wanted{ eastl::find_if( mVariants.begin(), mVariants.end(), [this]( const Variant &variant ) {
            return variant.mFeatures == mWanted;
        } ) };

        return wanted != mVariants.end() && wanted->mFailed ? PathShaderState::eFailed : PathShaderState::eBuilding;
    }

    auto PathShaderSpecialization::FindOrBuild( u32 features ) -> Variant & {
        const auto found{ eastl::find_if( mVariants.begin(), mVariants.end(), [features]( const Variant &variant ) {
            return variant.mFeatures == features;
        } ) };

        if ( found != mVariants.end() ) {
            return *found;
        }

        // The oldest variant that is neither bound nor building makes room.
        if ( mVariants.size() >= kMaxVariants ) {
            const auto unused{ eastl::find_if( mVariants.begin(), mVariants.end(), [this]( Variant &variant ) {
                return variant.mFeatures != mBound && IsReady( variant );
            } ) };

            if ( unused != mVariants.end() ) {
                mVariants.erase( unused );
            }
        }

        const eastl::array<shaders::ShaderMacro, 1> macros{ shaders::ShaderMacro{
            .mName = eastl::string{ kFeaturesMacro },
            .mValue = eastl::string{ string::Format( "{}u", features ).c_str() },
        } };

        auto &variant{ mVariants.push_back() };
        variant.mFeatures = features;

        for ( const auto pipeline: mPipelines ) {
            variant.mBuilds.push_back( mGraph->BuildPipelineVariant( pipeline, macros ) );
        }

        MKT_CORE_LOGGER_INFO( "Building the path tracer specialized for this scene ( features {:#x} ).", features );
        return variant;
    }

    auto PathShaderSpecialization::IsReady( Variant &variant ) -> bool {
        if ( variant.mFailed ) {
            return false;
        }

        for ( const auto &build: variant.mBuilds ) {
            if ( build.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                return false;
            }

            try {
                ( void )build.get();
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cannot build the path tracer specialized for this scene ( features {:#x} ): {}. "
                                       "The universal path tracer keeps tracing.", variant.mFeatures, error.what() );
                variant.mFailed = true;
                return false;
            }
        }

        return true;
    }

    auto PathShaderSpecialization::Bind( u32 features, const Variant *variant ) -> void {
        if ( features == mBound ) {
            return;
        }

        for ( usize index{}; index < mPipelines.size(); ++index ) {
            mGraph->BindPipelineVariant( mPipelines[index], variant ? variant->mBuilds[index].get() : rhi::PipelineHandle{} );
        }

        mBound = features;

        if ( variant ) {
            MKT_CORE_LOGGER_INFO( "Tracing with the path tracer specialized for this scene ( features {:#x} ).", features );
        }
    }
}// namespace mikoto::renderer
