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

#include <bit>

#include <Core/Exception.hh>

#include <Renderer/Rhi/QueryPool.hh>

namespace mikoto::renderer::rhi {

    static constexpr core::u32 kMaximumQueries{ 65536 };

    auto TimestampCalibration::IsValid() const -> bool {
        return mTickNanoseconds > 0.0;
    }

    auto TimestampCalibration::GetNanoseconds( const core::u64 ticks ) const -> core::f64 {
        // Whole ticks first: as floating point the counters would lose their last digits. Masked, a
        // counter that wrapped around still gives a small difference.
        const auto after{ ( ticks - mGpuTicks ) & mValidMask };
        const auto before{ ( mGpuTicks - ticks ) & mValidMask };
        const auto elapsed{ after <= before ? static_cast<core::f64>( after ) : -static_cast<core::f64>( before ) };

        return mCpuNanoseconds + elapsed * mTickNanoseconds;
    }

    auto GetValueCount( const QueryPoolDescription& description ) -> core::u32 {
        switch ( description.mType ) {
            case QueryType::eMeshShader:
            case QueryType::ePipelineStatistics:
                return static_cast<core::u32>( std::popcount( description.mStatisticsMask ) );
            case QueryType::eTransformFeedback:
                return 2;
            default:
                return 1;
        }
    }

    auto ResolveQueryPool( QueryPoolDescription description, const QueryCapabilities& capabilities ) -> QueryPoolDescription {
        if ( !capabilities.mSupported || !description.mCount || description.mCount > kMaximumQueries ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported query pool type or invalid query count." );
        }

        if ( description.mStatisticsMask & ~capabilities.mStatisticsMask ) {
            MKT_THROW_RUNTIME_ERROR( "Query pool requests unavailable pipeline statistics." );
        }

        if ( description.mPreciseOcclusion && !capabilities.mPreciseOcclusion ) {
            MKT_THROW_RUNTIME_ERROR( "Precise occlusion queries are unavailable." );
        }

        if ( !description.mStatisticsMask ) {
            description.mStatisticsMask = capabilities.mStatisticsMask;
        }

        return description;
    }

    auto ValidateQueries( const QueryPoolDescription& description, const core::u32 first, const core::u32 count ) -> void {
        if ( !count || first >= description.mCount || count > description.mCount - first ) {
            MKT_THROW_RUNTIME_ERROR( "GPU query range exceeds its pool." );
        }
    }
}// namespace mikoto::renderer::rhi
