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

#include <glm/glm.hpp>

#include <Animation/AnimationDocument.hh>
#include <Animation/ClipSettings.hh>

#include <Core/YamlParser.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr cstr kClipsKey{ "ClipSettings" };
    static constexpr i32 kClipsVersion{ 1 };
    static constexpr eastl::array<cstr, static_cast<usize>( RootMotion::eCount )> kRootMotionNames{ "Keep", "Extract", "Drop" };

    // Keys closer together than this are the same key.
    static constexpr f32 kSameTime{ 1e-3f };

    static auto GetCache() -> DocumentCache<ClipSettingsFile> & {
        static DocumentCache<ClipSettingsFile> cache{};
        return cache;
    }

    auto ClipCurve::SetKey( const f32 time, const f32 value ) -> void {
        const auto found{ eastl::find_if( mKeys.begin(), mKeys.end(), [time]( const ClipCurveKey &key ) {
            return key.mTime > time - kSameTime;
        } ) };

        if ( found != mKeys.end() && found->mTime < time + kSameTime ) {
            found->mValue = value;
        }
        else {
            mKeys.insert( found, ClipCurveKey{ .mTime = time, .mValue = value } );
        }
    }

    auto ClipCurve::Sample( const f32 time ) const -> f32 {
        if ( mKeys.empty() ) {
            return 0.0f;
        }

        const auto next{ eastl::upper_bound( mKeys.begin(), mKeys.end(), time, []( const f32 wanted, const ClipCurveKey &key ) {
            return wanted < key.mTime;
        } ) };

        if ( next == mKeys.begin() ) {
            return next->mValue;
        }

        const auto &last{ *( next - 1 ) };

        if ( next == mKeys.end() ) {
            return last.mValue;
        }

        return glm::mix( last.mValue, next->mValue, ( time - last.mTime ) / ( next->mTime - last.mTime ) );
    }

    auto AddCurve( eastl::vector<ClipCurve> &curves, ClipCurve curve, const bool keepsZero ) -> void {
        static constexpr f32 kSameValue{ 1e-4f };
        auto &keys{ curve.mKeys };

        const bool isZero{ eastl::all_of( keys.begin(), keys.end(), []( const ClipCurveKey &key ) { return glm::abs( key.mValue ) < kSameValue; } ) };
        const bool isKnown{ eastl::any_of( curves.begin(), curves.end(), [&curve]( const ClipCurve &other ) { return other.mName == curve.mName; } ) };

        if ( keys.empty() || isKnown || ( isZero && !keepsZero ) ) {
            return;
        }

        // A key goes while the line from the last one that stays still meets all those between.
        eastl::vector<ClipCurveKey> kept{ keys.front() };
        usize first{};

        for ( usize index{ 1 }; index < keys.size(); ++index ) {
            const bool isLast{ index + 1 == keys.size() };
            bool isNeeded{ isLast };

            for ( usize between{ first + 1 }; !isNeeded && between <= index; ++between ) {
                const auto &from{ keys[first] };
                const auto &to{ keys[index + 1] };
                const auto length{ to.mTime - from.mTime };
                const auto share{ length > 0.0f ? ( keys[between].mTime - from.mTime ) / length : 0.0f };
                isNeeded = glm::abs( glm::mix( from.mValue, to.mValue, share ) - keys[between].mValue ) > kSameValue;
            }

            if ( isNeeded ) {
                kept.push_back( keys[index] );
                first = index;
            }
        }

        if ( kept.size() == 2 && kept.front().mValue == kept.back().mValue ) {
            kept.pop_back();
        }

        keys = eastl::move( kept );
        curves.push_back( eastl::move( curve ) );
    }

    auto ClipSettings::IsPlain() const -> bool {
        return mRootMotion == RootMotion::eKeep && mEvents.empty() && mCurves.empty();
    }

    auto ClipSettingsFile::GetPath( const filesystem::Path &model ) -> filesystem::Path {
        auto path{ model.GetPathTyped<std::filesystem::path>() };
        path += kExtension;
        return filesystem::Path{ path };
    }

    auto ClipSettingsFile::GetRevision() -> u64 {
        return GetCache().GetRevision();
    }

    auto ClipSettingsFile::Load( const filesystem::Path &model ) -> eastl::shared_ptr<const ClipSettingsFile> {
        return GetCache().Find( GetPath( model ), &ClipSettingsFile::Read );
    }

    auto ClipSettingsFile::Reload( const filesystem::Path &model ) -> void {
        GetCache().Forget( GetPath( model ) );
    }

    auto ClipSettingsFile::Preview( const filesystem::Path &model ) const -> void {
        GetCache().Replace( GetPath( model ), eastl::make_shared<ClipSettingsFile>( *this ) );
    }

    auto ClipSettingsFile::Find( const eastl::string_view clip ) const -> const ClipSettings * {
        const auto found{ eastl::find_if( mClips.begin(), mClips.end(), [clip]( const ClipSettings &settings ) {
            return clip == eastl::string_view{ settings.mClip };
        } ) };

        return found == mClips.end() ? nullptr : found;
    }

    auto ClipSettingsFile::Edit( const eastl::string_view clip ) -> ClipSettings & {
        if ( const auto *found{ Find( clip ) } ) {
            return mClips[static_cast<usize>( found - mClips.begin() )];
        }

        mClips.push_back( { .mClip = eastl::string{ clip } } );
        return mClips.back();
    }

    auto ClipSettingsFile::Read( const filesystem::Path &path ) -> eastl::shared_ptr<const ClipSettingsFile> {
        const auto document{ ReadDocument( path, kClipsKey, kClipsVersion ) };

        if ( !document.IsDefined() ) {
            return nullptr;
        }

        auto file{ eastl::make_shared<ClipSettingsFile>() };

        for ( const auto &source: document["Clips"] ) {
            ClipSettings settings{
                .mClip = ToText( source["Clip"] ),
                .mRootMotion = ToEnum<RootMotion>( source["RootMotion"], kRootMotionNames ),
                .mRootTurns = source["RootTurns"].as<bool>( false ),
            };

            for ( const auto &event: source["Events"] ) {
                settings.mEvents.push_back( {
                    .mName = ToText( event["Name"] ),
                    .mTime = event["Time"].as<f32>( 0.0f ),
                    .mValue = event["Value"].as<f32>( 0.0f ),
                } );
            }

            for ( const auto &entry: source["Curves"] ) {
                ClipCurve curve{ .mName = ToText( entry["Name"] ) };

                for ( const auto &key: entry["Keys"] ) {
                    const auto pair{ ToFloat2( key ) };
                    curve.SetKey( pair.x, pair.y );
                }

                settings.mCurves.push_back( eastl::move( curve ) );
            }

            file->mClips.push_back( eastl::move( settings ) );
        }

        return file;
    }

    auto ClipSettingsFile::Save( const filesystem::Path &model ) const -> bool {
        yaml::Node document{};
        document[kClipsKey] = kClipsVersion;

        for ( const auto &settings: mClips ) {
            if ( settings.IsPlain() ) {
                continue;
            }

            yaml::Node clip{};
            clip["Clip"] = settings.mClip.c_str();
            clip["RootMotion"] = kRootMotionNames[static_cast<usize>( settings.mRootMotion )];
            clip["RootTurns"] = settings.mRootTurns;

            for ( const auto &event: settings.mEvents ) {
                yaml::Node entry{};
                entry["Name"] = event.mName.c_str();
                entry["Time"] = event.mTime;
                entry["Value"] = event.mValue;
                entry.SetStyle( yaml::NodeStyle::eFlow );
                clip["Events"].push_back( entry );
            }

            for ( const auto &curve: settings.mCurves ) {
                yaml::Node entry{};
                entry["Name"] = curve.mName.c_str();

                for ( const auto &key: curve.mKeys ) {
                    entry["Keys"].push_back( ToNode( float2{ key.mTime, key.mValue } ) );
                }

                clip["Curves"].push_back( entry );
            }

            document["Clips"].push_back( clip );
        }

        const auto saved{ WriteDocument( GetPath( model ), document ) };
        Preview( model );
        return saved;
    }
}// namespace mikoto::animation
