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
#include <string>
#include <vector>

#include <EASTL/algorithm.h>

#include <nlohmann/json.hpp>

#include <Multiplayer/PackedJson.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    static constexpr f64 kSmallDifference{ 1.0e-3 };

    // A fraction in a script is a 32-bit one nearly always; only those take 5 bytes instead of 9.
    static auto ShortenFractions( nlohmann::json &value ) -> void {
        if ( value.is_number_float() ) {
            value = static_cast<f64>( static_cast<f32>( value.get<f64>() ) );
            return;
        }

        if ( value.is_structured() ) {
            for ( auto &element: value ) {
                ShortenFractions( element );
            }
        }
    }

    auto PackJson( const eastl::string_view text ) -> Bytes {
        auto value = nlohmann::json::parse( text.begin(), text.end(), nullptr, false );

        if ( value.is_discarded() ) {
            return {};
        }

        ShortenFractions( value );
        const auto packed{ nlohmann::json::to_msgpack( value ) };
        return { packed.data(), packed.data() + packed.size() };
    }

    auto UnpackJson( const ByteView bytes ) -> eastl::optional<eastl::string> {
        const auto value = nlohmann::json::from_msgpack( bytes.begin(), bytes.end(), true, false );

        if ( value.is_discarded() || value.is_binary() ) {
            return eastl::nullopt;
        }

        // Text in it may be anything; what is no UTF-8 is replaced.
        return eastl::string{ value.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ).c_str() };
    }

    MKT_NODISCARD static auto IsAlmostSame( const nlohmann::json &a, const nlohmann::json &b ) -> bool {
        if ( a.is_number() && b.is_number() ) {
            return std::abs( a.get<f64>() - b.get<f64>() ) <= kSmallDifference;
        }

        if ( a.type() != b.type() ) {
            return false;
        }

        if ( !a.is_structured() ) {
            return a == b;
        }

        return a.size() == b.size() && eastl::equal( a.begin(), a.end(), b.begin(), []( const nlohmann::json &x, const nlohmann::json &y ) { return IsAlmostSame( x, y ); } );
    }

    auto IsAlmostSameJson( const eastl::string_view a, const eastl::string_view b ) -> bool {
        return a == b || IsAlmostSame( nlohmann::json::parse( a.begin(), a.end(), nullptr, false ), nlohmann::json::parse( b.begin(), b.end(), nullptr, false ) );
    }

}// namespace mikoto::multiplayer
