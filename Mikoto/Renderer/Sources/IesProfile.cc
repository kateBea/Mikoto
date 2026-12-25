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

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Core/IesProfile.hh>

namespace mikoto::renderer {
    using namespace core;

    static constexpr f32 kPi{ std::numbers::pi_v<f32> };
    static constexpr f32 kFullTurnDegrees{ 360.0f };
    static constexpr f32 kHalfTurnDegrees{ 180.0f };
    static constexpr f32 kQuarterTurnDegrees{ 90.0f };
    static constexpr f32 kSphereSolidAngle{ 4.0f * kPi };

    // LM-63's photometric types: 1 is type C ( vertical angles from the lamp axis ).
    static constexpr u32 kPhotometricTypeC{ 1 };
    // The ten numbers before the ballast line, and the three on it.
    static constexpr usize kHeaderNumbers{ 13 };

    /** Whitespace- and comma-separated numbers after a position. */
    class IesNumbers {
    public:
        explicit IesNumbers( eastl::string_view text )
            : mText{ text } {
        }

        auto Next() -> f32 {
            while ( mPosition < mText.size() && ( std::isspace( static_cast<unsigned char>( mText[mPosition] ) ) || mText[mPosition] == ',' ) ) {
                ++mPosition;
            }

            const auto start{ mPosition };
            while ( mPosition < mText.size() && !std::isspace( static_cast<unsigned char>( mText[mPosition] ) ) && mText[mPosition] != ',' ) {
                ++mPosition;
            }

            if ( start == mPosition ) {
                MKT_THROW_RUNTIME_ERROR( "The IES file ends early." );
            }

            return std::strtof( eastl::string{ mText.substr( start, mPosition - start ) }.c_str(), nullptr );
        }

    private:
        eastl::string_view mText{};
        usize mPosition{};
    };

    // Linear interpolation in a table of increasing angles: the segment and its fraction, or none
    // outside the table.
    static auto FindSegment( const eastl::vector<f32> &angles, const f32 angle, usize &index, f32 &fraction ) -> bool {
        if ( angles.size() == 1 ) {
            index = 0;
            fraction = 0.0f;
            return angle == angles.front();
        }

        if ( angle < angles.front() || angle > angles.back() ) {
            return false;
        }

        index = 0;
        while ( index + 2 < angles.size() && angle > angles[index + 1] ) {
            ++index;
        }

        const f32 span{ angles[index + 1] - angles[index] };
        fraction = span > 0.0f ? ( angle - angles[index] ) / span : 0.0f;
        return true;
    }

    // The horizontal angle the file covers for φ, by its symmetry: one plane ( 0 ), a quadrant
    // ( 0–90 ), a half ( 0–180 ) or all of it.
    static auto FoldHorizontalAngle( const f32 phi, const f32 last ) -> f32 {
        if ( last <= 0.0f ) {
            return 0.0f;
        }
        if ( last <= kQuarterTurnDegrees ) {
            const f32 half{ std::fmod( phi, kHalfTurnDegrees ) };
            return half > kQuarterTurnDegrees ? kHalfTurnDegrees - half : half;
        }
        if ( last <= kHalfTurnDegrees ) {
            return phi > kHalfTurnDegrees ? kFullTurnDegrees - phi : phi;
        }
        return phi;
    }

    auto ParseIesProfile( const eastl::string_view text ) -> IesProfile {
        const auto tilt{ text.find( "TILT=" ) };
        if ( tilt == eastl::string_view::npos ) {
            MKT_THROW_RUNTIME_ERROR( "Not an IES ( LM-63 ) file: no TILT line." );
        }

        const auto lineEnd{ text.find( '\n', tilt ) };
        if ( lineEnd == eastl::string_view::npos ) {
            MKT_THROW_RUNTIME_ERROR( "The IES file ends after its TILT line." );
        }

        IesNumbers numbers{ text.substr( lineEnd + 1 ) };

        // TILT=INCLUDE carries the lamp's tilt table: its geometry, count, angles and factors.
        if ( text.substr( tilt, lineEnd - tilt ).find( "INCLUDE" ) != eastl::string_view::npos ) {
            ( void )numbers.Next();
            const auto pairs{ static_cast<u32>( numbers.Next() ) };
            for ( u32 value{}; value < 2 * pairs; ++value ) {
                ( void )numbers.Next();
            }
        }

        f32 header[kHeaderNumbers]{};
        for ( auto &value: header ) {
            value = numbers.Next();
        }

        const auto verticalCount{ static_cast<u32>( header[3] ) };
        const auto horizontalCount{ static_cast<u32>( header[4] ) };
        const auto photometricType{ static_cast<u32>( header[5] ) };

        if ( photometricType != kPhotometricTypeC ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "IES photometric type {} is not read; only type C ( 1 ) is.", photometricType ) );
        }
        if ( verticalCount == 0 || horizontalCount == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "The IES file has no angles." );
        }

        eastl::vector<f32> vertical( verticalCount );
        eastl::vector<f32> horizontal( horizontalCount );
        eastl::vector<f32> candela( usize{ verticalCount } * horizontalCount );

        for ( auto &angle: vertical ) {
            angle = numbers.Next();
        }
        for ( auto &angle: horizontal ) {
            angle = numbers.Next();
        }
        for ( auto &value: candela ) {
            value = glm::max( numbers.Next(), 0.0f );
        }

        // Candela table rows are horizontal angles, each with every vertical angle.
        const auto lookUp{ [&]( const f32 theta, const f32 phi ) -> f32 {
            usize v{};
            usize h{};
            f32 tv{};
            f32 th{};

            if ( !FindSegment( vertical, theta, v, tv ) || !FindSegment( horizontal, FoldHorizontalAngle( phi, horizontal.back() ), h, th ) ) {
                return 0.0f;
            }

            const usize v1{ glm::min( v + 1, vertical.size() - 1 ) };
            const usize h1{ glm::min( h + 1, horizontal.size() - 1 ) };
            const auto at{ [&]( usize row, usize column ) { return candela[row * verticalCount + column]; } };
            const f32 first{ at( h, v ) + ( at( h, v1 ) - at( h, v ) ) * tv };
            const f32 second{ at( h1, v ) + ( at( h1, v1 ) - at( h1, v ) ) * tv };
            return first + ( second - first ) * th;
        } };

        // Texel centres over θ ∈ [ 0, 180° ] and φ ∈ [ 0, 360° ).
        IesProfile profile{};
        profile.mValues.resize( kIesSampleCount );
        const f32 thetaStep{ kHalfTurnDegrees / kIesVerticalSamples };
        const f32 phiStep{ kFullTurnDegrees / kIesHorizontalSamples };
        f32 integral{};

        for ( u32 row{}; row < kIesVerticalSamples; ++row ) {
            const f32 theta{ ( static_cast<f32>( row ) + 0.5f ) * thetaStep };
            const f32 sine{ std::sin( glm::radians( theta ) ) };

            for ( u32 column{}; column < kIesHorizontalSamples; ++column ) {
                const f32 value{ lookUp( theta, ( static_cast<f32>( column ) + 0.5f ) * phiStep ) };
                profile.mValues[row * kIesHorizontalSamples + column] = value;
                integral += value * sine * glm::radians( thetaStep ) * glm::radians( phiStep );
            }
        }

        if ( integral <= 0.0f ) {
            MKT_THROW_RUNTIME_ERROR( "The IES profile emits no light." );
        }

        const f32 mean{ integral / kSphereSolidAngle };
        for ( auto &value: profile.mValues ) {
            value /= mean;
        }
        return profile;
    }

    auto LoadIesProfile( const filesystem::Path &path ) -> IesProfile {
        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot open the IES file {}.", path.GetC_Str() ) );
        }

        const std::string text{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
        return ParseIesProfile( { text.data(), text.size() } );
    }

    auto CreateIesProfileTexture( rhi::IGpuDevice &device, const IesProfile &profile ) -> rhi::TextureHandle {
        return device.CreateTexture( rhi::TextureCreateDescription{}
            .SetWidth( kIesHorizontalSamples )
            .SetHeight( kIesVerticalSamples )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetFormat( rhi::Format::eR32_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource )
            .SetInitialData( rhi::TextureData{
                .mBytes = memory::BufferSpanHandle::New( profile.mValues.data(), profile.mValues.size() * sizeof( f32 ) ),
                .mFormat = rhi::Format::eR32_FLOAT,
            } ) );
    }
}// namespace mikoto::renderer
