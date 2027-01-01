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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Animation/AnimationDocument.hh>
#include <Core/YamlParser.hh>
#include <Scripting/Api/AnimatableProperties.hh>
#include <Sequencer/SequenceDocument.hh>

namespace mikoto::sequencer {

    using namespace mikoto::core;

    static constexpr i32 kVersion{ 1 };
    static constexpr cstr kVersionKey{ "Sequence" };

    static constexpr eastl::array<cstr, static_cast<usize>( SequenceTrackType::eCount )> kTrackTypes{
        "Transform",
        "Property",
        "Active",
        "Attach",
        "Animation",
        "Goal",
        "Morph",
        "Play",
        "Audio",
        "Event",
        "Camera",
        "Fade",
        "Subtitle",
        "SlowMotion",
        "Sequence",
    };
    static constexpr eastl::array<cstr, static_cast<usize>( CurveInterpolation::eCount )> kInterpolations{ "Cubic", "Linear", "Constant" };
    static constexpr eastl::array<cstr, static_cast<usize>( CurveTangent::eCount )> kTangents{ "Auto", "Free", "Broken" };
    static constexpr eastl::array<cstr, static_cast<usize>( CurveEnd::eCount )> kEnds{ "Hold", "Repeat", "RepeatWithOffset" };

    static constexpr eastl::array<SequenceChannel, kTransformChannels> kTransform{ {
        { "PositionX", 0.0 },
        { "PositionY", 0.0 },
        { "PositionZ", 0.0 },
        { "RotationX", 0.0 },
        { "RotationY", 0.0 },
        { "RotationZ", 0.0 },
        { "ScaleX", 1.0 },
        { "ScaleY", 1.0 },
        { "ScaleZ", 1.0 },
    } };
    static constexpr eastl::array<SequenceChannel, 4> kVector{ { { "X", 0.0 }, { "Y", 0.0 }, { "Z", 0.0 }, { "W", 0.0 } } };
    static constexpr eastl::array<SequenceChannel, 4> kColor{ { { "Red", 0.0 }, { "Green", 0.0 }, { "Blue", 0.0 }, { "Alpha", 1.0 } } };
    static constexpr eastl::array<SequenceChannel, 1> kValue{ { { "Value", 0.0 } } };
    static constexpr eastl::array<SequenceChannel, 1> kWeight{ { { "Weight", 1.0 } } };
    static constexpr eastl::array<SequenceChannel, 1> kStrength{ { { "Strength", 1.0 } } };
    static constexpr eastl::array<SequenceChannel, 1> kSpeed{ { { "Speed", 1.0 } } };
    static constexpr eastl::array<SequenceChannel, 2> kSound{ { { "Volume", 1.0 }, { "Pitch", 1.0 } } };

    static auto GetCache() -> animation::DocumentCache<SequenceDocument> & {
        static animation::DocumentCache<SequenceDocument> cache{};
        return cache;
    }

    // ---------------------------------------------------------------- Sections

    auto SequenceSection::GetWeight( const f64 time ) const -> f32 {
        const auto ramp{ []( const f64 passed, const Tick length ) {
            return length <= 0 ? 1.0 : glm::smoothstep( 0.0, 1.0, passed / static_cast<f64>( length ) );
        } };

        return static_cast<f32>( ramp( time - static_cast<f64>( mRange.mStart ), mEaseIn ) * ramp( static_cast<f64>( mRange.mEnd ) - time, mEaseOut ) );
    }

    auto SequenceSection::GetInnerTime( const f64 time ) const -> f64 {
        return static_cast<f64>( mOffset ) + ( time - static_cast<f64>( mRange.mStart ) ) * static_cast<f64>( mSpeed );
    }

    auto SequenceSection::Evaluate( const usize channel, const f64 time, const f64 fallback ) const -> f64 {
        return channel < mCurves.size() ? mCurves[channel].Evaluate( time, fallback ) : fallback;
    }

    auto SequenceSection::operator==( const SequenceSection &other ) const -> bool {
        return mID == other.mID && mRange == other.mRange && mEaseIn == other.mEaseIn && mEaseOut == other.mEaseOut && mKeeps == other.mKeeps &&
               mCurves == other.mCurves && mName == other.mName && mPath.GetPath() == other.mPath.GetPath() && mTarget == other.mTarget &&
               mOffset == other.mOffset && mSpeed == other.mSpeed && mLoops == other.mLoops && mRootMotion == other.mRootMotion && mColor == other.mColor;
    }

    // ---------------------------------------------------------------- Tracks and bindings

    auto SequenceTrack::GetChannels() const -> eastl::span<const SequenceChannel> {
        switch ( mType ) {
            case SequenceTrackType::eTransform: return kTransform;
            case SequenceTrackType::eAttach: return eastl::span{ kTransform }.first( kScaleChannel );
            case SequenceTrackType::eAnimation:
            case SequenceTrackType::eGoal: return kWeight;
            case SequenceTrackType::ePlay:
            case SequenceTrackType::eFade: return kStrength;
            case SequenceTrackType::eAudio: return kSound;
            case SequenceTrackType::eSlowMotion: return kSpeed;
            case SequenceTrackType::eMorph: return kValue;
            case SequenceTrackType::eProperty: break;
            default: return {};
        }

        const auto *property{ scripting::api::FindAnimatableProperty( mProperty ) };

        if ( !property ) {
            return {};
        }

        switch ( property->mKind ) {
            case scripting::api::AnimatableKind::eColor: return kColor;
            case scripting::api::AnimatableKind::eVector: return eastl::span{ kVector }.first( property->mChannels );
            default: return kValue;
        }
    }

    auto SequenceTrack::FindSection( const SequenceID id ) const -> const SequenceSection * {
        const auto found{ eastl::find_if( mSections.begin(), mSections.end(), [id]( const SequenceSection &section ) { return section.mID == id; } ) };
        return found != mSections.end() ? &*found : nullptr;
    }

    auto SequenceTrack::FindSection( const SequenceID id ) -> SequenceSection * {
        return const_cast<SequenceSection *>( eastl::as_const( *this ).FindSection( id ) );
    }

    auto SequenceTrack::IsOfActor( const SequenceTrackType type ) -> bool {
        return type <= SequenceTrackType::eEvent;
    }

    auto SequenceTrack::IsOfSequence( const SequenceTrackType type ) -> bool {
        return type >= SequenceTrackType::eAudio;
    }

    auto SequenceTrack::GetTypeName( const SequenceTrackType type ) -> cstr {
        return kTrackTypes[static_cast<usize>( type )];
    }

    auto SequenceBinding::IsSpawned() const -> bool {
        return !mPrefab.IsEmpty();
    }

    auto SequenceBinding::operator==( const SequenceBinding &other ) const -> bool {
        return mID == other.mID && mName == other.mName && mActor == other.mActor && mPrefab.GetPath() == other.mPrefab.GetPath();
    }

    // ---------------------------------------------------------------- The document

    auto SequenceDocument::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const SequenceDocument> {
        return GetCache().Find( path, &SequenceDocument::Read );
    }

    auto SequenceDocument::Preview( const filesystem::Path &path, const SequenceDocument &document ) -> void {
        GetCache().Replace( path, eastl::make_shared<SequenceDocument>( document ) );
    }

    auto SequenceDocument::Reload( const filesystem::Path &path ) -> void {
        GetCache().Forget( path );
    }

    auto SequenceDocument::GetRevision() -> u64 {
        return GetCache().GetRevision();
    }

    auto SequenceDocument::NewID() -> SequenceID {
        return mNextID++;
    }

    auto SequenceDocument::AddBinding( const eastl::string_view name ) -> SequenceBinding & {
        return mBindings.push_back( { .mID = NewID(), .mName = eastl::string{ name } } ), mBindings.back();
    }

    auto SequenceDocument::AddTrack( const SequenceTrackType type, const SequenceID binding, const eastl::string_view property ) -> SequenceTrack & {
        // Beside the binding's other tracks.
        const auto last{ eastl::find_if( mTracks.rbegin(), mTracks.rend(), [binding]( const SequenceTrack &track ) { return track.mBinding == binding; } ) };

        return *mTracks.insert( last != mTracks.rend() ? last.base() : mTracks.end(), {
            .mID = NewID(),
            .mType = type,
            .mBinding = binding,
            .mProperty = eastl::string{ property },
        } );
    }

    auto SequenceDocument::AddSection( SequenceTrack &track, const TickRange &range ) -> SequenceSection & {
        track.mSections.push_back( {
            .mID = NewID(),
            .mRange = range,
        } );
        track.mSections.back().mCurves.resize( track.GetChannels().size() );

        return track.mSections.back();
    }

    auto SequenceDocument::RemoveBinding( const SequenceID id ) -> void {
        eastl::erase_if( mBindings, [id]( const SequenceBinding &binding ) { return binding.mID == id; } );
        eastl::erase_if( mTracks, [id]( const SequenceTrack &track ) { return track.mBinding == id; } );

        for ( auto &track: mTracks ) {
            for ( auto &section: track.mSections ) {
                section.mTarget = section.mTarget == id ? SequenceID{} : section.mTarget;
            }
        }
    }

    auto SequenceDocument::RemoveTrack( const SequenceID id ) -> void {
        eastl::erase_if( mTracks, [id]( const SequenceTrack &track ) { return track.mID == id; } );
    }

    auto SequenceDocument::RemoveSection( const SequenceID id ) -> void {
        for ( auto &track: mTracks ) {
            eastl::erase_if( track.mSections, [id]( const SequenceSection &section ) { return section.mID == id; } );
        }
    }

    auto SequenceDocument::FindBinding( const SequenceID id ) const -> const SequenceBinding * {
        const auto found{ eastl::find_if( mBindings.begin(), mBindings.end(), [id]( const SequenceBinding &binding ) { return binding.mID == id; } ) };
        return found != mBindings.end() ? &*found : nullptr;
    }

    auto SequenceDocument::FindBinding( const SequenceID id ) -> SequenceBinding * {
        return const_cast<SequenceBinding *>( eastl::as_const( *this ).FindBinding( id ) );
    }

    auto SequenceDocument::FindBinding( const eastl::string_view name ) const -> const SequenceBinding * {
        const auto found{ eastl::find_if( mBindings.begin(), mBindings.end(), [name]( const SequenceBinding &binding ) { return binding.mName == name; } ) };
        return found != mBindings.end() ? &*found : nullptr;
    }

    auto SequenceDocument::FindTrack( const SequenceID id ) const -> const SequenceTrack * {
        const auto found{ eastl::find_if( mTracks.begin(), mTracks.end(), [id]( const SequenceTrack &track ) { return track.mID == id; } ) };
        return found != mTracks.end() ? &*found : nullptr;
    }

    auto SequenceDocument::FindTrack( const SequenceID id ) -> SequenceTrack * {
        return const_cast<SequenceTrack *>( eastl::as_const( *this ).FindTrack( id ) );
    }

    auto SequenceDocument::FindTrack( const SequenceTrackType type, const SequenceID binding, const eastl::string_view property ) -> SequenceTrack * {
        const auto found{ eastl::find_if( mTracks.begin(), mTracks.end(), [&]( const SequenceTrack &track ) {
            return track.mType == type && track.mBinding == binding && track.mProperty == property;
        } ) };

        return found != mTracks.end() ? &*found : nullptr;
    }

    auto SequenceDocument::FindMarker( const eastl::string_view name ) const -> const SequenceMarker * {
        const auto found{ eastl::find_if( mMarkers.begin(), mMarkers.end(), [name]( const SequenceMarker &marker ) { return marker.mName == name; } ) };
        return found != mMarkers.end() ? &*found : nullptr;
    }

    auto SequenceDocument::SnapToFrame( const Tick time ) const -> Tick {
        return std::llround( static_cast<f64>( time ) / static_cast<f64>( mFrameLength ) ) * mFrameLength;
    }

    // ---------------------------------------------------------------- The file

    static auto MakeFlow() -> yaml::Node {
        yaml::Node node{ yaml::NodeType::eSequence };
        node.SetStyle( yaml::NodeStyle::eFlow );
        return node;
    }

    static auto ToPath( const filesystem::Path &file, const yaml::Node &node ) -> filesystem::Path {
        return node && node.IsScalar() && !node.Scalar().empty() ? animation::FromDocumentPath( file, node.Scalar() ) : filesystem::Path{};
    }

    static auto ToNode( const TickRange &range ) -> yaml::Node {
        auto node{ MakeFlow() };
        node.push_back( range.mStart );
        node.push_back( range.mEnd );
        return node;
    }

    static auto ToRange( const yaml::Node &node, const TickRange &fallback ) -> TickRange {
        if ( !node || !node.IsSequence() || node.size() != 2 ) {
            return fallback;
        }

        const TickRange range{ node[0].as<Tick>( fallback.mStart ), node[1].as<Tick>( fallback.mEnd ) };

        return { range.mStart, eastl::max( range.mStart + 1, range.mEnd ) };
    }

    // A key is [ time, value ], with its interpolation after it unless that is Cubic, and its tangents after
    // that where they are set by hand.
    static auto ToNode( const CurveKey &key ) -> yaml::Node {
        auto node{ MakeFlow() };
        node.push_back( key.mTime );
        node.push_back( key.mValue );

        const auto byHand{ key.mTangent != CurveTangent::eAuto };

        if ( byHand || key.mInterpolation != CurveInterpolation::eCubic ) {
            node.push_back( kInterpolations[static_cast<usize>( key.mInterpolation )] );
        }

        if ( byHand ) {
            node.push_back( kTangents[static_cast<usize>( key.mTangent )] );
            node.push_back( key.mArrive );
            node.push_back( key.mLeave );
        }

        return node;
    }

    static auto ToKey( const yaml::Node &node ) -> CurveKey {
        const auto finite{ []( const yaml::Node &value ) {
            const auto number{ value.as<f64>( 0.0 ) };
            return std::isfinite( number ) ? number : 0.0;
        } };
        CurveKey key{ .mTime = node[0].as<Tick>(), .mValue = finite( node[1] ) };

        if ( node.size() > 2 ) {
            key.mInterpolation = animation::ToEnum<CurveInterpolation>( node[2], kInterpolations );
        }

        if ( node.size() > 5 ) {
            key.mTangent = animation::ToEnum<CurveTangent>( node[3], kTangents );
            key.mArrive = finite( node[4] );
            key.mLeave = finite( node[5] );
        }

        return key;
    }

    static auto ToNode( const Curve &curve ) -> yaml::Node {
        yaml::Node node{};

        if ( curve.GetEndBefore() != CurveEnd::eHold ) {
            node["Before"] = kEnds[static_cast<usize>( curve.GetEndBefore() )];
        }

        if ( curve.GetEndAfter() != CurveEnd::eHold ) {
            node["After"] = kEnds[static_cast<usize>( curve.GetEndAfter() )];
        }

        auto keys{ MakeFlow() };

        for ( const auto &key: curve.GetKeys() ) {
            keys.push_back( ToNode( key ) );
        }

        node["Keys"] = keys;
        return node;
    }

    static auto ToCurve( const yaml::Node &node ) -> Curve {
        Curve curve{};
        eastl::vector<CurveKey> keys{};

        for ( const auto &key: node["Keys"] ) {
            if ( key.IsSequence() && key.size() >= 2 ) {
                keys.push_back( ToKey( key ) );
            }
        }

        curve.SetKeys( eastl::move( keys ) );
        curve.SetEnds( animation::ToEnum<CurveEnd>( node["Before"], kEnds ), animation::ToEnum<CurveEnd>( node["After"], kEnds ) );
        return curve;
    }

    static auto ToNode( const SequenceTrack &track, const SequenceSection &section, const filesystem::Path &file ) -> yaml::Node {
        static const SequenceSection kDefaults{};
        yaml::Node node{};
        node["ID"] = section.mID;
        node["Range"] = ToNode( section.mRange );

        // Only what differs is written.
        const auto write{ [&node]( const cstr key, const auto &value, const auto &fallback ) {
            if ( !( value == fallback ) ) {
                node[key] = value;
            }
        } };
        write( "EaseIn", section.mEaseIn, kDefaults.mEaseIn );
        write( "EaseOut", section.mEaseOut, kDefaults.mEaseOut );
        write( "Keeps", section.mKeeps, kDefaults.mKeeps );
        write( "Target", section.mTarget, kDefaults.mTarget );
        write( "Offset", section.mOffset, kDefaults.mOffset );
        write( "Speed", section.mSpeed, kDefaults.mSpeed );
        write( "Loops", section.mLoops, kDefaults.mLoops );
        write( "RootMotion", section.mRootMotion, kDefaults.mRootMotion );

        if ( !section.mName.empty() ) {
            node["Name"] = section.mName.c_str();
        }

        if ( !section.mPath.IsEmpty() ) {
            node["Path"] = animation::ToDocumentPath( file, section.mPath );
        }

        if ( section.mColor != kDefaults.mColor ) {
            node["Color"] = animation::ToNode( float3{ section.mColor } );
            node["Alpha"] = section.mColor.a;
        }

        const auto channels{ track.GetChannels() };

        for ( usize index{}; index < channels.size() && index < section.mCurves.size(); ++index ) {
            if ( !section.mCurves[index].IsEmpty() ) {
                node["Curves"][channels[index].mName] = ToNode( section.mCurves[index] );
            }
        }

        return node;
    }

    static auto ToSection( const SequenceTrack &track, const yaml::Node &node, const filesystem::Path &file ) -> SequenceSection {
        SequenceSection section{
            .mID = node["ID"].as<SequenceID>( 0 ),
            .mRange = ToRange( node["Range"], { 0, kTicksPerSecond } ),
            .mEaseIn = eastl::max<Tick>( node["EaseIn"].as<Tick>( 0 ), 0 ),
            .mEaseOut = eastl::max<Tick>( node["EaseOut"].as<Tick>( 0 ), 0 ),
            .mKeeps = node["Keeps"].as<bool>( false ),
            .mName = animation::ToText( node["Name"] ),
            .mPath = ToPath( file, node["Path"] ),
            .mTarget = node["Target"].as<SequenceID>( 0 ),
            .mOffset = node["Offset"].as<Tick>( 0 ),
            .mSpeed = node["Speed"].as<f32>( 1.0f ),
            .mLoops = node["Loops"].as<bool>( false ),
            .mRootMotion = node["RootMotion"].as<bool>( false ),
        };

        section.mColor = { animation::ToFloat3( node["Color"], float3{ section.mColor } ), node["Alpha"].as<f32>( 1.0f ) };

        for ( const auto &channel: track.GetChannels() ) {
            const auto curve{ node["Curves"] ? node["Curves"][channel.mName] : yaml::Node{} };
            section.mCurves.push_back( curve && curve.IsMap() ? ToCurve( curve ) : Curve{} );
        }

        return section;
    }

    auto SequenceDocument::Save( const filesystem::Path &path ) const -> bool {
        yaml::Node document{};
        document[kVersionKey] = kVersion;
        document["FrameLength"] = mFrameLength;
        document["Range"] = ToNode( mRange );

        for ( const auto &binding: mBindings ) {
            yaml::Node node{};
            node["ID"] = binding.mID;
            node["Name"] = binding.mName.c_str();

            if ( binding.mActor != 0 ) {
                node["Actor"] = binding.mActor;
            }

            if ( binding.IsSpawned() ) {
                node["Prefab"] = animation::ToDocumentPath( path, binding.mPrefab );
            }

            document["Bindings"].push_back( node );
        }

        for ( const auto &track: mTracks ) {
            yaml::Node node{};
            node["ID"] = track.mID;
            node["Type"] = SequenceTrack::GetTypeName( track.mType );

            if ( track.mBinding != 0 ) {
                node["Binding"] = track.mBinding;
            }

            if ( !track.mProperty.empty() ) {
                node["Property"] = track.mProperty.c_str();
            }

            if ( track.mMuted ) {
                node["Muted"] = true;
            }

            if ( track.mShortestTurn ) {
                node["ShortestTurn"] = true;
            }

            for ( const auto &section: track.mSections ) {
                node["Sections"].push_back( ToNode( track, section, path ) );
            }

            for ( const auto &event: track.mEvents ) {
                yaml::Node moment{};
                moment["Time"] = event.mTime;
                moment["Name"] = event.mName.c_str();
                node["Events"].push_back( moment );
            }

            document["Tracks"].push_back( node );
        }

        for ( const auto &marker: mMarkers ) {
            yaml::Node node{};
            node["Time"] = marker.mTime;
            node["Name"] = marker.mName.c_str();
            document["Markers"].push_back( node );
        }

        return animation::WriteDocument( path, document );
    }

    auto SequenceDocument::Read( const filesystem::Path &path ) -> eastl::shared_ptr<const SequenceDocument> {
        const auto node{ animation::ReadDocument( path, kVersionKey, kVersion ) };

        if ( !node ) {
            return nullptr;
        }

        auto document{ eastl::make_shared<SequenceDocument>() };
        const auto use{ [&document]( const SequenceID id ) {
            document->mNextID = eastl::max( document->mNextID, id + 1 );
        } };
        document->mFrameLength = eastl::max<Tick>( node["FrameLength"].as<Tick>( document->mFrameLength ), 1 );
        document->mRange = ToRange( node["Range"], document->mRange );

        for ( const auto &entry: node["Bindings"] ) {
            document->mBindings.push_back( {
                .mID = entry["ID"].as<SequenceID>( 0 ),
                .mName = animation::ToText( entry["Name"] ),
                .mActor = entry["Actor"].as<u64>( 0 ),
                .mPrefab = ToPath( path, entry["Prefab"] ),
            } );
            use( document->mBindings.back().mID );
        }

        for ( const auto &entry: node["Tracks"] ) {
            SequenceTrack track{
                .mID = entry["ID"].as<SequenceID>( 0 ),
                .mType = animation::ToEnum<SequenceTrackType>( entry["Type"], kTrackTypes ),
                .mBinding = entry["Binding"].as<SequenceID>( 0 ),
                .mProperty = animation::ToText( entry["Property"] ),
                .mMuted = entry["Muted"].as<bool>( false ),
                .mShortestTurn = entry["ShortestTurn"].as<bool>( false ),
            };
            use( track.mID );

            for ( const auto &section: entry["Sections"] ) {
                track.mSections.push_back( ToSection( track, section, path ) );
                use( track.mSections.back().mID );
            }

            for ( const auto &event: entry["Events"] ) {
                track.mEvents.push_back( { .mTime = event["Time"].as<Tick>( 0 ), .mName = animation::ToText( event["Name"] ) } );
            }

            document->mTracks.push_back( eastl::move( track ) );
        }

        for ( const auto &entry: node["Markers"] ) {
            document->mMarkers.push_back( { .mTime = entry["Time"].as<Tick>( 0 ), .mName = animation::ToText( entry["Name"] ) } );
        }

        return document;
    }

}// namespace mikoto::sequencer
