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

#include <Scene/Components/MorphComponents.hh>

namespace mikoto::scene {

    using namespace core;

    // Names that mean the same thing, as tools and avatar formats write them: letters and digits only, in lower case.
    using Words = std::initializer_list<eastl::string_view>;

    // Shorter words would be found at the end of others.
    static constexpr usize kShortestEnding{ 5 };

    static auto Simplify( const eastl::string_view name ) -> eastl::string {
        eastl::string simple{};

        for ( const auto letter: name ) {
            const auto code{ static_cast<ubyte>( letter ) };
            const bool isUpper{ letter >= 'A' && letter <= 'Z' };
            const bool isKept{ isUpper || ( letter >= 'a' && letter <= 'z' ) || ( letter >= '0' && letter <= '9' ) || code >= 0x80 };

            if ( isKept ) {
                simple.push_back( isUpper ? static_cast<char>( letter - 'A' + 'a' ) : letter );
            }
        }

        return simple;
    }

    // The name itself, or one that ends in it: exporters like to put the mesh in front.
    static auto FindWord( const eastl::span<const eastl::string> names, const eastl::string_view word ) -> const eastl::string * {
        const eastl::string *ending{};

        for ( const auto &name: names ) {
            const auto simple{ Simplify( name ) };

            if ( eastl::string_view{ simple } == word ) {
                return &name;
            }

            if ( ending == nullptr && word.size() >= kShortestEnding && eastl::string_view{ simple }.ends_with( word ) ) {
                ending = &name;
            }
        }

        return ending;
    }

    // The first group of which @p names has every word.
    static auto FindGroup( const eastl::span<const eastl::string> names, const std::initializer_list<Words> groups ) -> eastl::vector<eastl::string> {
        for ( const auto &words: groups ) {
            eastl::vector<eastl::string> found{};

            for ( const auto word: words ) {
                if ( const auto *name{ FindWord( names, word ) } ) {
                    found.push_back( *name );
                }
            }

            if ( found.size() == words.size() ) {
                return found;
            }
        }

        return {};
    }

    auto FindBlinkTargets( const eastl::span<const eastl::string> names ) -> eastl::vector<eastl::string> {
        return FindGroup( names, {
            { "blink" },
            { "まばたき" },
            { "瞬き" },
            { "eyeclose" },
            { "eyesclose" },
            { "eyesclosed" },
            { "closeeyes" },
            { "eyeblinkleft", "eyeblinkright" },
            { "eyeblinkl", "eyeblinkr" },
            { "blinkleft", "blinkright" },
            { "blinkl", "blinkr" },
            { "eyeclosel", "eyecloser" },
            { "eyesclosedl", "eyesclosedr" },
        } );
    }

    auto FindMouthTargets( const eastl::span<const eastl::string> names ) -> eastl::vector<eastl::string> {
        return FindGroup( names, {
            { "あ" },
            { "aa" },
            { "vrcvaa" },
            { "visemeaa" },
            { "fclmtha" },
            { "mouthopen" },
            { "openmouth" },
            { "jawopen" },
            { "moutha" },
            { "a" },
        } );
    }

    auto MorphTargetsComponent::SetWeight( const eastl::string_view name, const f32 value ) -> void {
        const auto found{ eastl::find_if( mWeights.begin(), mWeights.end(), [name]( const MorphWeight &weight ) { return eastl::string_view{ weight.mName } == name; } ) };

        if ( found != mWeights.end() ) {
            found->mValue = value;
        }
        else {
            mWeights.push_back( { .mName = eastl::string{ name }, .mValue = value } );
        }
    }

    auto MorphTargetsComponent::ResetWeight( const eastl::string_view name ) -> void {
        eastl::erase_if( mWeights, [name]( const MorphWeight &weight ) { return eastl::string_view{ weight.mName } == name; } );
    }

    auto MorphTargetsComponent::ResetWeights() -> void {
        mWeights.clear();
    }

    auto MorphTargetsComponent::FindWeight( const eastl::string_view name ) const -> const f32 * {
        const auto found{ eastl::find_if( mWeights.begin(), mWeights.end(), [name]( const MorphWeight &weight ) { return eastl::string_view{ weight.mName } == name; } ) };
        return found != mWeights.end() ? &found->mValue : nullptr;
    }

    auto MorphTargetsComponent::GetWeights() const -> eastl::span<const MorphWeight> {
        return { mWeights.data(), mWeights.size() };
    }

    auto BlinkComponent::Sanitize() -> void {
        static constexpr f32 kShortestInterval{ 0.2f };
        static constexpr f32 kShortestBlink{ 0.02f };
        static constexpr f32 kLongestBlink{ 5.0f };
        mInterval = glm::max( mInterval, kShortestInterval );
        mDuration = glm::clamp( mDuration, kShortestBlink, kLongestBlink );
        mAmount = glm::clamp( mAmount, 0.0f, 1.0f );
    }

    auto LipSyncComponent::Sanitize() -> void {
        static constexpr f32 kMostAmount{ 4.0f };
        static constexpr f32 kLongestSmoothing{ 1.0f };
        mAmount = glm::clamp( mAmount, 0.0f, kMostAmount );
        mSmoothing = glm::clamp( mSmoothing, 0.0f, kLongestSmoothing );
    }
}// namespace mikoto::scene
