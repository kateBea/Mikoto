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

#include <charconv>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/utility.h>

#include <ankerl/unordered_dense.h>

#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

#include <Application/GitChanges.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    using Values = std::vector<std::pair<std::string, std::string>>;

    static constexpr u64 kLargestComparedBytes{ 32ull << 20 };
    static constexpr usize kMostLines{ 4000 };
    static constexpr usize kMostValues{ 2000 };
    static constexpr usize kMostActorValues{ 40 };
    static constexpr usize kLongestValue{ 160 };
    static constexpr i64 kLongestVector{ 4 }; // Longer lists are compared number by number.

    // A zero this early means that a file isn't text; git looks for the same.
    static constexpr usize kCheckedForText{ 8000 };

    static constexpr eastl::array<std::string_view, 5> kPictures{ ".png", ".jpg", ".jpeg", ".tga", ".bmp" };

    // The endings that Mikoto writes start with the first; the others are older ones.
    static constexpr std::string_view kDocument{ ".mkt" };
    static constexpr eastl::array<std::string_view, 2> kOtherDocuments{ ".mfunc", ".mpc" };

    static constexpr std::string_view kCompressedStart{ "\x28\xb5\x2f\xfd", 4 };
    static constexpr std::string_view kComponent{ "Component" };
    static constexpr char kPathSeparator{ '/' };

    // Not values of an actor.
    static constexpr const char *kID{ "ID" };
    static constexpr const char *kObjects{ "Objects" };
    static constexpr const char *kChildren{ "Children" };
    static constexpr const char *kTag{ "TagComponent" };
    static constexpr const char *kName{ "Name" };

    static auto ReadDiskFile( const std::filesystem::path &path ) -> eastl::optional<std::string> {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            return eastl::nullopt;
        }

        return std::string{ std::istreambuf_iterator<char>{ file }, {} };
    }

    static auto WriteDiskFile( const std::filesystem::path &path, const std::string &bytes ) -> void {
        std::filesystem::create_directories( path.parent_path() );
        std::ofstream{ path, std::ios::binary | std::ios::trunc }.write( bytes.data(), static_cast<std::streamsize>( bytes.size() ) );
    }

    static auto GetExtension( const eastl::string &path ) -> std::string {
        std::string name{ path.data(), path.size() };
        name.erase( 0, name.rfind( kPathSeparator ) + 1 );
        const auto dot{ name.find( '.' ) };
        name = dot == std::string::npos ? std::string{} : name.substr( dot );

        for ( auto &letter: name ) {
            letter = letter >= 'A' && letter <= 'Z' ? static_cast<char>( letter - 'A' + 'a' ) : letter;
        }

        return name;
    }

    static auto IsPicture( const std::string &extension ) -> bool {
        return eastl::any_of( kPictures.begin(), kPictures.end(), [&extension]( const std::string_view picture ) { return extension.ends_with( picture ); } );
    }

    static auto IsDocument( const std::string &extension ) -> bool {
        return extension.find( kDocument ) != std::string::npos || eastl::find( kOtherDocuments.begin(), kOtherDocuments.end(), std::string_view{ extension } ) != kOtherDocuments.end();
    }

    static auto IsText( const std::string &bytes ) -> bool {
        return std::string_view{ bytes }.substr( 0, kCheckedForText ).find( '\0' ) == std::string_view::npos;
    }

    // A scene can be saved compressed.
    static auto Decode( std::string bytes, const std::filesystem::path &folder ) -> std::string {
        if ( !bytes.starts_with( kCompressedStart ) ) {
            return bytes;
        }

        const auto path{ folder / "Compressed" };
        WriteDiskFile( path, bytes );
        const auto file{ filesystem::FileHandle::New( filesystem::Path{ path } ) };
        const auto &text{ file->GetDecodedContents( kLargestComparedBytes ) };
        return { text.data(), text.size() };
    }

    // Splits "UseGravity" into "Use gravity", and leaves names such as IOR alone.
    static auto MakeReadable( std::string_view name ) -> std::string {
        if ( name.size() > kComponent.size() && name.ends_with( kComponent ) ) {
            name.remove_suffix( kComponent.size() );
        }

        const auto isCapital{ []( const char letter ) { return letter >= 'A' && letter <= 'Z'; } };
        const auto isSmall{ []( const char letter ) { return letter >= 'a' && letter <= 'z'; } };
        std::string text{};

        for ( usize index{}; index < name.size(); ++index ) {
            const auto letter{ name[index] };
            const bool startsWord{ index > 0 && isCapital( letter ) && ( isSmall( name[index - 1] ) || ( index + 1 < name.size() && isSmall( name[index + 1] ) ) ) };

            if ( startsWord && name[index - 1] != ' ' ) {
                text += ' ';
            }

            const bool isAlone{ index + 1 >= name.size() || !isSmall( name[index + 1] ) };
            text += startsWord && !isAlone ? static_cast<char>( letter - 'A' + 'a' ) : letter;
        }

        return text;
    }

    // "TransformComponent/Position" is the transform's position.
    static auto MakeValueName( const std::string &path ) -> eastl::string {
        const auto first{ path.find( kPathSeparator ) };

        if ( first == std::string::npos ) {
            return MakeReadable( path ).c_str();
        }

        const auto last{ path.rfind( kPathSeparator ) };
        return ( MakeReadable( path.substr( 0, first ) ) + ": " + MakeReadable( path.substr( last + 1 ) ) ).c_str();
    }

    static auto MakeValueText( const std::string &value ) -> eastl::string {
        eastl::string text{ value.data(), eastl::min( value.size(), kLongestValue ) };

        if ( value.size() > kLongestValue ) {
            text += "...";
        }

        return text;
    }

    static auto IsVector( const yaml::Node &node ) -> bool {
        if ( !node.IsSequence() || node.size() > static_cast<usize>( kLongestVector ) ) {
            return false;
        }

        for ( const auto &part: node ) {
            if ( !part.IsScalar() ) {
                return false;
            }
        }

        return true;
    }

    // Lists every value below a node with the way to it.
    static auto CollectValues( const yaml::Node &node, const std::string &path, Values &values ) -> void {
        if ( node.IsMap() ) {
            for ( const auto &entry: node ) {
                const auto &key{ entry.first.Scalar() };
                CollectValues( entry.second, path.empty() ? key : path + kPathSeparator + key, values );
            }
        }
        else if ( IsVector( node ) ) {
            std::string text{};

            for ( const auto &part: node ) {
                text += ( text.empty() ? "" : ", " ) + part.Scalar();
            }

            values.emplace_back( path, eastl::move( text ) );
        }
        else if ( node.IsSequence() ) {
            usize index{};

            for ( const auto &part: node ) {
                CollectValues( part, path + kPathSeparator + std::to_string( ++index ), values );
            }
        }
        else {
            values.emplace_back( path, node.IsScalar() ? node.Scalar() : std::string{} );
        }
    }

    // An actor of a scene, or what a file has besides its actors.
    struct Part {
        eastl::string mName{};
        u64 mID{};
        u64 mParent{};
        std::vector<std::pair<std::string, Values>> mGroups{}; // Its components.
    };

    using Parts = std::vector<Part>;

    static auto CollectGroups( const yaml::Node &node, const std::initializer_list<std::string_view> skipped, Part &part ) -> void {
        for ( const auto &entry: node ) {
            const auto &key{ entry.first.Scalar() };

            if ( eastl::find( skipped.begin(), skipped.end(), std::string_view{ key } ) == skipped.end() ) {
                CollectValues( entry.second, key, part.mGroups.emplace_back( key, Values{} ).second );
            }
        }
    }

    static auto CollectActors( const yaml::Node &actors, const u64 parent, Parts &parts ) -> void {
        if ( !actors.IsSequence() ) {
            return;
        }

        for ( const auto &actor: actors ) {
            Part part{ .mID = actor[kID].as<u64>( 0 ), .mParent = parent };

            if ( const auto tag{ actor[kTag] }; tag.IsMap() ) {
                part.mName = tag[kName].as<std::string>( std::string{} ).c_str();
            }

            const auto id{ part.mID };
            CollectGroups( actor, { kID, kChildren, "Type" }, part );
            parts.push_back( eastl::move( part ) );
            CollectActors( actor[kChildren], id, parts );
        }
    }

    // The file itself comes first.
    static auto CollectParts( const std::string &text ) -> Parts {
        const auto document{ YamlParser::Parse( text ) };
        Parts parts( 1 );

        if ( document.IsMap() ) {
            CollectGroups( document, { kObjects }, parts.front() );
            CollectActors( document[kObjects], 0, parts );
        }

        return parts;
    }

    template<typename Entry>
    static auto FindValue( const std::vector<std::pair<std::string, Entry>> &entries, const std::string &name ) -> const Entry * {
        const auto found{ eastl::find_if( entries.begin(), entries.end(), [&name]( const auto &entry ) { return entry.first == name; } ) };
        return found == entries.end() ? nullptr : &found->second;
    }

    // Both lists are nearly always in the same order, so the search starts where the last one ended.
    static auto CompareValues( const Values &before, const Values &after, eastl::vector<GitValueChange> &changes ) -> void {
        ankerl::unordered_dense::map<std::string_view, std::string_view> old{};

        for ( const auto &[name, value]: before ) {
            old.emplace( name, value );
        }

        for ( const auto &[name, value]: after ) {
            const auto found{ old.find( name ) };

            if ( found == old.end() ) {
                changes.push_back( { .mName = MakeValueName( name ), .mAfter = MakeValueText( value ) } );
                continue;
            }

            if ( found->second != value ) {
                changes.push_back( { .mName = MakeValueName( name ), .mBefore = MakeValueText( std::string{ found->second } ), .mAfter = MakeValueText( value ) } );
            }

            old.erase( found );
        }

        for ( const auto &[name, value]: before ) {
            if ( old.contains( name ) ) {
                changes.push_back( { .mName = MakeValueName( name ), .mBefore = MakeValueText( value ) } );
            }
        }
    }

    static auto CompareParts( const Part &before, const Part &after ) -> eastl::vector<GitValueChange> {
        eastl::vector<GitValueChange> changes{};

        for ( const auto &[name, values]: after.mGroups ) {
            if ( const auto *old{ FindValue( before.mGroups, name ) } ) {
                CompareValues( *old, values, changes );
            }
            else {
                changes.push_back( { .mName = MakeReadable( name ).c_str(), .mState = GitFileState::eNew } );
            }
        }

        for ( const auto &[name, values]: before.mGroups ) {
            if ( !FindValue( after.mGroups, name ) ) {
                changes.push_back( { .mName = MakeReadable( name ).c_str(), .mState = GitFileState::eDeleted } );
            }
        }

        return changes;
    }

    auto CompareDocuments( const std::string &before, const std::string &after, GitFileChange &change ) -> void {
        const auto oldParts{ CollectParts( before ) };
        const auto newParts{ CollectParts( after ) };
        ankerl::unordered_dense::map<u64, const Part *> oldActors{};
        ankerl::unordered_dense::map<u64, eastl::string> names{};

        for ( const auto &part: oldParts ) {
            oldActors.emplace( part.mID, &part );
            names[part.mID] = part.mName;
        }

        for ( const auto &part: newParts ) {
            names[part.mID] = part.mName;
        }

        const auto add{ [&change]( const Part &part, GitValueChange value ) -> void {
            if ( change.mValues.size() >= kMostValues ) {
                change.mIsCut = true;
                return;
            }

            value.mActor = part.mName;
            value.mActorID = part.mID;
            change.mValues.push_back( eastl::move( value ) );
        } };

        for ( const auto &part: newParts ) {
            const auto found{ oldActors.find( part.mID ) };

            if ( found == oldActors.end() ) {
                ++change.mNewActors;
                add( part, { .mState = GitFileState::eNew } );
                continue;
            }

            const auto &old{ *found->second };
            auto values{ CompareParts( old, part ) };

            if ( old.mParent != part.mParent ) {
                values.push_back( { .mName = "Parent", .mBefore = names[old.mParent], .mAfter = names[part.mParent] } );
            }

            change.mIsCut |= values.size() > kMostActorValues;
            change.mChangedActors += part.mID != 0 && !values.empty() ? 1 : 0;

            for ( usize index{}; index < eastl::min<usize>( values.size(), kMostActorValues ); ++index ) {
                add( part, eastl::move( values[index] ) );
            }

            oldActors.erase( found );
        }

        for ( const auto &part: oldParts ) {
            if ( oldActors.contains( part.mID ) ) {
                ++change.mDeletedActors;
                add( part, { .mState = GitFileState::eDeleted } );
            }
        }
    }

    // https://git-scm.com/docs/git-diff#_generating_patch_text_with_p
    auto ParseGitLines( std::string_view text, const usize limit ) -> eastl::vector<GitLine> {
        eastl::vector<GitLine> lines{};
        u32 before{};
        u32 after{};
        bool isInside{}; // Past the names of the files.

        while ( !text.empty() && lines.size() < limit ) {
            const auto end{ text.find( '\n' ) };
            auto line{ text.substr( 0, end ) };
            text.remove_prefix( end == std::string_view::npos ? text.size() : end + 1 );

            if ( line.ends_with( '\r' ) ) {
                line.remove_suffix( 1 );
            }

            // "@@ -12,4 +12,6 @@": where the part starts in both versions.
            if ( line.starts_with( "@@ -" ) ) {
                line.remove_prefix( 4 );
                std::from_chars( line.data(), line.data() + line.size(), before );
                line.remove_prefix( eastl::min( line.find( '+' ), line.size() - 1 ) + 1 );
                std::from_chars( line.data(), line.data() + line.size(), after );

                if ( !lines.empty() ) {
                    lines.push_back( {} );
                }

                isInside = true;
                continue;
            }

            // "\ No newline at end of file" isn't a line of the file.
            if ( !isInside || line.empty() || line.front() == '\\' ) {
                continue;
            }

            const auto sign{ line.front() };
            line.remove_prefix( 1 );
            lines.push_back( { .mNumber = sign == '-' ? before : after, .mSign = sign, .mText = { line.data(), line.size() } } );
            before += sign != '+' ? 1 : 0;
            after += sign != '-' ? 1 : 0;
        }

        return lines;
    }

    // A new file has nothing to be compared with, so all of its lines are new.
    static auto ListNewLines( std::string_view text, const usize limit ) -> eastl::vector<GitLine> {
        eastl::vector<GitLine> lines{};

        while ( !text.empty() && lines.size() < limit ) {
            const auto end{ text.find( '\n' ) };
            auto line{ text.substr( 0, end ) };
            text.remove_prefix( end == std::string_view::npos ? text.size() : end + 1 );

            if ( line.ends_with( '\r' ) ) {
                line.remove_suffix( 1 );
            }

            lines.push_back( { .mNumber = static_cast<u32>( lines.size() + 1 ), .mSign = '+', .mText = { line.data(), line.size() } } );
        }

        return lines;
    }

    static auto KeepPicture( const eastl::optional<std::string> &bytes, const std::filesystem::path &path ) -> GitPicture {
        if ( !bytes ) {
            return {};
        }

        WriteDiskFile( path, *bytes );
        return { .mFile = path, .mBytes = bytes->size() };
    }

    auto CompareGitFile( const GitStatus &status, const GitComparison &comparison, const std::filesystem::path &folder ) -> GitFileChange {
        const auto &file{ comparison.mFile };
        const auto &name{ file.mPath };
        const auto path{ status.mRoot / std::filesystem::path{ std::u8string{ reinterpret_cast<const char8_t *>( name.data() ), name.size() } } };
        GitFileChange change{ .mFile = file };

        if ( file.mState == GitFileState::eConflict || file.mState == GitFileState::eDeleted ) {
            change.mNote = file.mState == GitFileState::eConflict ? GitChangeNote::eConflict : GitChangeNote::eDeleted;
            return change;
        }

        std::error_code error{};
        change.mNote = file.mState == GitFileState::eNew ? GitChangeNote::eNew : GitChangeNote::eChanged;
        change.mBytes = comparison.mAfter.empty() ? std::filesystem::file_size( path, error ) : 0;

        if ( error || change.mBytes > kLargestComparedBytes ) {
            change.mNote = file.mState == GitFileState::eNew ? GitChangeNote::eNew : GitChangeNote::eTooLarge;
            return change;
        }

        const auto after{ comparison.mAfter.empty() ? ReadDiskFile( path ) : ReadGitFile( status, comparison.mAfter, name ) };
        const auto before{ file.mState == GitFileState::eNew ? eastl::optional<std::string>{} : ReadGitFile( status, comparison.mBefore, name ) };
        const auto extension{ GetExtension( name ) };

        if ( !after ) {
            return change;
        }

        change.mBytes = after->size();

        if ( IsPicture( extension ) ) {
            const auto ending{ path.extension() };
            change.mKind = GitChangeKind::ePictures;
            change.mBefore = KeepPicture( before, ( folder / "Before" ).replace_extension( ending ) );
            change.mAfter = KeepPicture( after, ( folder / "After" ).replace_extension( ending ) );
            return change;
        }

        if ( before && IsDocument( extension ) && eastl::max( before->size(), after->size() ) <= kLargestComparedBytes ) {
            try {
                CompareDocuments( Decode( *before, folder ), Decode( *after, folder ), change );
                change.mKind = change.mValues.empty() ? GitChangeKind::eNote : GitChangeKind::eValues;
                change.mNote = GitChangeNote::eSame;
                return change;
            } catch ( const std::exception & ) {
                // Not what its name says; its lines still show what changed.
                change = { .mFile = file, .mNote = change.mNote, .mBytes = change.mBytes };
            }
        }

        if ( IsDocument( extension ) && !before ) {
            return change;
        }

        if ( !IsText( *after ) || ( before && !IsText( *before ) ) ) {
            return change;
        }

        change.mLines = before ? ParseGitLines( ReadGitLines( status, comparison.mBefore, comparison.mAfter, name ), kMostLines ) : ListNewLines( *after, kMostLines );
        change.mIsCut = change.mLines.size() >= kMostLines;
        change.mKind = change.mLines.empty() ? GitChangeKind::eNote : GitChangeKind::eLines;
        change.mNote = change.mLines.empty() && before ? GitChangeNote::eSame : change.mNote;
        return change;
    }

}// namespace mikoto::editor
