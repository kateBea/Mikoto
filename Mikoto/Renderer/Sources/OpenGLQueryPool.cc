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

#include <iterator>

#include <EASTL/utility.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Renderer/Rhi/OpenGL/OpenGLEsFunctions.hh>
#include <Renderer/Rhi/OpenGL/OpenGLHelpers.hh>
#include <Renderer/Rhi/OpenGL/OpenGLQueryPool.hh>

namespace mikoto::renderer::opengl {

    // By PipelineStatistic.
    static constexpr GLenum kStatistics[]{
        GL_VERTICES_SUBMITTED_ARB,
        GL_PRIMITIVES_SUBMITTED_ARB,
        GL_VERTEX_SHADER_INVOCATIONS_ARB,
        GL_GEOMETRY_SHADER_INVOCATIONS,
        GL_GEOMETRY_SHADER_PRIMITIVES_EMITTED_ARB,
        GL_CLIPPING_INPUT_PRIMITIVES_ARB,
        GL_CLIPPING_OUTPUT_PRIMITIVES_ARB,
        GL_FRAGMENT_SHADER_INVOCATIONS_ARB,
        GL_TESS_CONTROL_SHADER_PATCHES_ARB,
        GL_TESS_EVALUATION_SHADER_INVOCATIONS_ARB,
        GL_COMPUTE_SHADER_INVOCATIONS_ARB,
    };

    auto QueryPool::GetCapabilities( rhi::QueryType type, rhi::QueueType queue ) -> rhi::QueryCapabilities {
        rhi::QueryCapabilities result{};

        if ( queue != rhi::QueueType::eGraphics && queue != rhi::QueueType::eCompute && queue != rhi::QueueType::eTransfer ) {
            result.mReason = "No OpenGL query support on this queue.";
            return result;
        }

        if ( type == rhi::QueryType::eTimestamp || type == rhi::QueryType::eElapsedTimer ) {
            GLint bits{};
            glGetQueryiv( type == rhi::QueryType::eTimestamp ? GL_TIMESTAMP : GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &bits );
            result.mSupported = bits > 0;
            result.mTimestampPeriodNs = 1.0;
            result.mTimestampValidBits = bits;
        }
        else if ( type == rhi::QueryType::eOcclusion && queue == rhi::QueueType::eGraphics ) {
            result.mSupported = true;
            result.mPreciseOcclusion = !IsEsContext();
        }
        else if ( type == rhi::QueryType::ePipelineStatistics && queue != rhi::QueueType::eTransfer &&
                  ( GLAD_GL_VERSION_4_6 || GLAD_GL_ARB_pipeline_statistics_query ) ) {

            for ( core::u32 i{}; i < std::size( kStatistics ); ++i ) {

                if ( queue == rhi::QueueType::eCompute && i != static_cast<core::u32>( rhi::PipelineStatistic::eComputeInvocations ) ) {
                    continue;
                }

                GLint bits{};
                glGetQueryiv( kStatistics[i], GL_QUERY_COUNTER_BITS, &bits );

                if ( bits > 0 ) {
                    result.mStatisticsMask |= core::u64{ 1 } << i;
                }
            }

            result.mSupported = result.mStatisticsMask != 0;
        }
        else if ( type == rhi::QueryType::eTransformFeedback && queue == rhi::QueueType::eGraphics && !IsEsContext() ) {
            result.mSupported = true;
        }

        if ( result.mSupported ) {
            result.mReason = "";
        }
        else {
            result.mReason = "Query type is unavailable in this OpenGL backend or queue.";
        }

        return result;
    }

    QueryPool::QueryPool( const rhi::QueryPoolDescription &description, eastl::shared_ptr<DeviceState> state )
        : mState{ eastl::move( state ) },
          mDescription{ description } {
    }

    QueryPool::~QueryPool() {
        Destroy();
    }

    auto QueryPool::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mDescription = rhi::ResolveQueryPool( mDescription, mDevice->GetQueryCapabilities( mDescription.mType, mDescription.mQueue ) );
        mState->Enter();
        SelectTargets();

        mQueries.resize( mDescription.mCount * mTargets.size() );

        for ( core::usize query{}; query < mQueries.size(); ++query ) {
            glCreateQueries( mTargets[query % mTargets.size()], 1, &mQueries[query] );
        }

        CheckError( "query pool creation" );
        mIsAllocated = true;
    }

    auto QueryPool::SelectTargets() -> void {
        switch ( mDescription.mType ) {
            case rhi::QueryType::eTimestamp:
                mTargets = { GL_TIMESTAMP };
                break;
            case rhi::QueryType::eElapsedTimer:
                mTargets = { GL_TIME_ELAPSED };
                break;
            case rhi::QueryType::eOcclusion:
                mTargets = { static_cast<GLenum>( mDescription.mPreciseOcclusion ? GL_SAMPLES_PASSED : GL_ANY_SAMPLES_PASSED ) };
                break;
            case rhi::QueryType::ePipelineStatistics:
                for ( core::u32 counter{}; counter < std::size( kStatistics ); ++counter ) {
                    if ( mDescription.mStatisticsMask & ( core::u64{ 1 } << counter ) ) {
                        mTargets.push_back( kStatistics[counter] );
                    }
                }
                break;
            case rhi::QueryType::eTransformFeedback: {
                GLint streams{};
                glGetIntegerv( GL_MAX_VERTEX_STREAMS, &streams );

                if ( mDescription.mStream >= static_cast<core::u32>( streams ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Transform feedback stream is invalid." );
                }

                mTargets = { GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, GL_PRIMITIVES_GENERATED };
                break;
            }
            default:
                MKT_THROW_RUNTIME_ERROR( "Unsupported OpenGL query type." );
        }
    }

    auto QueryPool::Destroy() -> void {
        if ( !mQueries.empty() ) {
            mState->Retire( [queries = eastl::move( mQueries )] {
                glDeleteQueries( static_cast<GLsizei>( queries.size() ), queries.data() );
            } );
        }

        mIsAllocated = false;
    }

    auto QueryPool::Reset( const core::u32 first, const core::u32 count ) -> void {
        // Beginning a query again discards its old value.
        rhi::ValidateQueries( mDescription, first, count );
    }

    auto QueryPool::Begin( const core::u32 index ) const -> void {
        for ( core::usize target{}; target < mTargets.size(); ++target ) {
            glBeginQueryIndexed( mTargets[target], mDescription.mStream, mQueries[index * mTargets.size() + target] );
        }
    }

    auto QueryPool::End( MKT_UNUSED_VAR const core::u32 index ) const -> void {
        for ( const auto target: mTargets ) {
            glEndQueryIndexed( target, mDescription.mStream );
        }
    }

    auto QueryPool::WriteTimestamp( const core::u32 index ) const -> void {
        glQueryCounter( mQueries[index], GL_TIMESTAMP );
    }

    auto QueryPool::GetDescription() const -> const rhi::QueryPoolDescription & {
        return mDescription;
    }

    auto QueryPool::Read( const core::u32 first, const eastl::span<core::u64> values ) const -> bool {
        MKT_BEGIN_PROFILER();
        mState->Enter();
        rhi::ValidateQueries( mDescription, first, static_cast<core::u32>( values.size() / mTargets.size() ) );
        const auto *queries{ mQueries.data() + first * mTargets.size() };

        for ( core::usize index{}; index < values.size(); ++index ) {
            GLuint isAvailable{};
            glGetQueryObjectuiv( queries[index], GL_QUERY_RESULT_AVAILABLE, &isAvailable );

            if ( !isAvailable ) {
                return false;
            }

            GLuint64 value{};
            glGetQueryObjectui64v( queries[index], GL_QUERY_RESULT, &value );
            values[index] = value;
        }

        return true;
    }
}// namespace mikoto::renderer::opengl
