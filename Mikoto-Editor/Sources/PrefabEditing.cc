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

#include <cstdint>
#include <exception>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

#include <Application/EditorState.hh>
#include <Application/PrefabEditing.hh>
#include <Application/SceneUndo.hh>

#include <Assets/Prefab.hh>

#include <Core/Profiler.hh>

#include <Engine/RuntimeConsole.hh>

#include <Math/Random.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <imgui.h>

namespace mikoto::editor {
    // Other programs write prefabs too, and Git does.
    static constexpr std::chrono::milliseconds kFollowInterval{ 1000 };

    // How soon a value that is being dragged shows as changed. Large prefabs take longer to compare and wait longer.
    static constexpr std::chrono::milliseconds kCompareInterval{ 250 };
    static constexpr core::i32 kCompareShare{ 20 };

    static auto GetGuid( const scene::Actor &actor ) -> core::u64 {
        return actor.GetComponent<scene::TagComponent>().GetGuid();
    }

    static auto GetInstance( const scene::World &world, const core::u64 id ) -> const scene::PrefabInstanceComponent * {
        const auto *actor{ world.FindByID( id ) };
        return actor && actor->HasComponent<scene::PrefabInstanceComponent>() ? &actor->GetComponent<scene::PrefabInstanceComponent>() : nullptr;
    }

    // Whose folder materials without a file would be saved in.
    static auto GetOwner( const scene::World &world ) -> filesystem::Path {
        const auto &source{ world.GetSourcePath() };
        return source.IsEmpty() ? filesystem::Path{ std::filesystem::current_path() / "Scene.mktscn" } : source;
    }

    static auto ReadBytes( const filesystem::Path &file ) -> std::string {
        std::ifstream stream{ file.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        return { std::istreambuf_iterator<char>{ stream }, {} };
    }

    static auto WriteBytes( const filesystem::Path &file, const std::string &bytes ) -> void {
        std::ofstream stream{ file.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream.write( bytes.data(), static_cast<std::streamsize>( bytes.size() ) );
        stream.close();

        if ( !stream ) {
            throw std::runtime_error{ std::string{ "Can't write " } + file.GetC_Str() };
        }

        scene::PrefabFiles::Get().Forget( file );
    }

    // Materials of a document that ExpandRecord or ApplyPrefabChanges made are files. Those the snapshot holds are taken from it again.
    static auto KeepMaterials( yaml::Node document, const scene::ActorArchive &archive, const std::vector<std::string> &files ) -> void {
        const yaml::Node &before{ archive.mDocument };

        for ( auto material: document["Materials"] ) {
            const auto found{ std::find( files.begin(), files.end(), material["MaterialPath"].as<std::string>() ) };

            if ( found != files.end() ) {
                material["MaterialPath"] = before["Materials"][static_cast<core::usize>( found - files.begin() )]["MaterialPath"].as<std::string>();
            }
        }
    }

    static auto SetText( ActorSnapshot &snapshot ) -> void {
        const auto text{ core::YamlParser::Write( snapshot.mArchive.mDocument ) };
        snapshot.mText.assign( text.data(), text.size() );
    }

    // The same actors after @p edit changed what differs from their prefabs, and with what the files say today.
    static auto Rebuild( const scene::World &world, const ActorSnapshot &before, const eastl::function<void( yaml::Node )> &edit = {} ) -> ActorSnapshot {
        const auto owner{ GetOwner( world ) };
        const auto known{ scene::GetMaterialFiles( before.mArchive, owner ) };
        const yaml::Node &source{ before.mArchive.mDocument };

        auto files{ known };
        yaml::Node objects{ yaml::NodeType::eSequence };

        for ( const auto &object: source["Objects"] ) {
            auto collapsed{ scene::CollapsePrefabs( object, files ) };

            if ( edit ) {
                edit( collapsed );
            }

            const auto expanded{ scene::ExpandRecord( collapsed, files, owner ) };
            files = scene::GetMaterialFiles( expanded, owner );
            objects.push_back( expanded["Objects"][0] );
        }

        yaml::Node materials{ yaml::NodeType::eSequence };

        for ( const auto &file: files ) {
            yaml::Node material{ yaml::NodeType::eMap };
            material["MaterialPath"] = file;
            materials.push_back( material );
        }

        yaml::Node document{ yaml::NodeType::eMap };
        document["Version"] = source["Version"].as<core::i32>();
        document["Scene"] = source["Scene"].as<std::string>( "" );
        document["Objects"] = objects;
        document["Materials"] = materials;
        KeepMaterials( document, before.mArchive, known );

        auto after{ before };
        after.mArchive.mDocument.reset( document );
        SetText( after );
        return after;
    }

    static auto Replace( EditorState &state, const ActorSnapshot &before, const ActorSnapshot &after ) -> void {
        ReplaceActors( *state.mActiveScene, before, after );
        state.ValidateSelection();
        state.RefreshSelection();
    }

    static auto CaptureOne( const scene::World &world, const core::u64 id ) -> ActorSnapshot {
        return CaptureActors( world, eastl::span<const core::u64>{ &id, 1 } );
    }

    /** Changes that an actor gave to its prefab: the file's contents, and the actor. */
    class PrefabAppliedCommand final : public IUndoCommand {
    public:
        PrefabAppliedCommand( filesystem::Path file, std::string bytesBefore, std::string bytesAfter, ActorSnapshot before, ActorSnapshot after )
            : mFile{ eastl::move( file ) },
              mBytesBefore{ std::move( bytesBefore ) },
              mBytesAfter{ std::move( bytesAfter ) },
              mBefore{ eastl::move( before ) },
              mAfter{ eastl::move( after ) } {
        }

        auto Undo( EditorState &state ) -> void override {
            WriteBytes( mFile, mBytesBefore );
            ReplaceActors( *state.mActiveScene, mAfter, mBefore );
        }

        auto Redo( EditorState &state ) -> void override {
            WriteBytes( mFile, mBytesAfter );
            ReplaceActors( *state.mActiveScene, mBefore, mAfter );
        }

        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override {
            return sizeof( *this ) + mBytesBefore.size() + mBytesAfter.size() + mBefore.GetMemorySize() + mAfter.GetMemorySize();
        }

    private:
        filesystem::Path mFile{};
        std::string mBytesBefore{};
        std::string mBytesAfter{};
        ActorSnapshot mBefore{};
        ActorSnapshot mAfter{};
    };

    static auto ApplyNow( EditorState &state, const core::u64 root, const std::vector<scene::PrefabChange> &changes ) -> void {
        auto &world{ *state.mActiveScene };
        const auto *instance{ GetInstance( world, root ) };

        if ( !instance || !instance->IsLinked() || !instance->GetMissing().empty() ) {
            return;
        }

        const filesystem::Path file{ instance->GetSourcePath() };
        auto before{ CaptureOne( world, root ) };
        const auto files{ scene::GetMaterialFiles( before.mArchive, GetOwner( world ) ) };
        auto document{ scene::ApplyPrefabChanges( std::as_const( before.mArchive.mDocument )["Objects"][0], files, changes ) };
        KeepMaterials( document, before.mArchive, files );

        scene::ActorArchive archive{ before.mArchive };
        archive.mDocument.reset( document );

        // Read first, for what isn't about its actors: its name, and whether it is compressed.
        asset::Prefab prefab{};
        prefab.Deserialize( file );
        prefab.SetContents( eastl::move( archive ) );

        auto bytesBefore{ ReadBytes( file ) };
        prefab.Serialize( file );
        auto bytesAfter{ ReadBytes( file ) };

        auto after{ Rebuild( world, before ) };
        Replace( state, before, after );
        state.mUndo.Push( state, MKT_LOC( "undo_apply_to_prefab" ), eastl::make_unique<PrefabAppliedCommand>( file, std::move( bytesBefore ), std::move( bytesAfter ), eastl::move( before ), eastl::move( after ) ) );
    }

    static auto SaveNow( EditorState &state, const core::u64 id, const filesystem::Path &chosen, const bool isVariant ) -> void {
        auto &world{ *state.mActiveScene };
        const auto *actor{ world.FindByID( id ) };

        if ( !actor ) {
            return;
        }

        const auto outer{ PrefabEditing::FindRoot( world, id ) };
        const auto *instance{ GetInstance( world, id ) };
        asset::Prefab prefab{ actor->GetComponent<scene::TagComponent>().GetTag() };
        const auto file{ prefab.GetSavePath( chosen ).ToAbsolute() };

        if ( outer == id && instance->IsLinked() && instance->GetSourcePath().ToAbsolute() == file && file.Exists() ) {
            auto snapshot{ CaptureOne( world, id ) };
            const auto changes{ scene::FindPrefabChanges( std::as_const( snapshot.mArchive.mDocument )["Objects"][0], scene::GetMaterialFiles( snapshot.mArchive, GetOwner( world ) ) ) };
            ApplyNow( state, id, changes );
            return;
        }

        prefab.Capture( world, *actor, isVariant );

        for ( const auto &part: prefab.GetLinkedPrefabs() ) {
            if ( scene::PrefabFiles::Get().Contains( part, file ) ) {
                throw std::runtime_error{ string::Format( fmt::runtime( MKT_LOC( "prefab_in_itself" ).c_str() ), part.GetStem() ).c_str() };
            }
        }

        auto before{ CaptureOne( world, id ) };
        prefab.Serialize( file );

        // It stays a part of the prefab that it is in. One that is open alone has no link to itself.
        if ( state.mOpenPrefab.mRoot == id ) {
            return;
        }

        if ( outer != 0 && outer != id ) {
            engine::RuntimeConsole::Get()->Info( string::Format( fmt::runtime( MKT_LOC( "prefab_saved_part" ).c_str() ), prefab.GetName(), GetInstance( world, outer )->GetPrefabName() ).c_str() );
            return;
        }

        auto after{ before };
        after.mArchive.mDocument.reset( yaml::Clone( before.mArchive.mDocument ) );
        scene::LinkPrefabCopy( after.mArchive.mDocument["Objects"][0], *scene::PrefabFiles::Get().Load( file ) );
        SetText( after );
        Replace( state, before, after );
        state.mUndo.Push( state, MKT_LOC( "undo_link_prefab" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
    }

    // "Demon variant", or with a number if there is one.
    static auto FindFreeFile( const filesystem::Path &prefab ) -> std::filesystem::path {
        const auto folder{ prefab.GetPathTyped<std::filesystem::path>().parent_path() };
        const auto name{ string::Format( fmt::runtime( MKT_LOC( "prefab_variant_name" ).c_str() ), prefab.GetStem() ) };

        for ( core::u32 number{ 1 };; ++number ) {
            const auto file{ folder / filesystem::Path{ ( number == 1 ? name : string::Format( "{} {}", name, number ) ) + ".mktprefab" }.GetPathTyped<std::filesystem::path>() };

            if ( !std::filesystem::exists( file ) ) {
                return file;
            }
        }
    }

    static auto MakeVariantNow( EditorState &state, const filesystem::Path &chosen ) -> void {
        const auto base{ scene::PrefabFiles::Get().Load( chosen ) };
        const filesystem::Path file{ FindFreeFile( base->mPath ) };

        // A root that only says what it follows.
        yaml::Node record{ yaml::NodeType::eMap };
        record["Type"] = 0;
        record["ID"] = static_cast<core::u64>( static_cast<core::u32>( math::random::Guid{} ) );
        record["Prefab"]["PrefabPath"] = std::string{ base->mPath.GetC_Str() };
        record["Prefab"]["Name"] = base->mName;
        record["Children"] = yaml::Node{ yaml::NodeType::eSequence };

        const auto expanded{ scene::ExpandRecord( record, {}, base->mPath ) };
        scene::ActorArchive archive{};
        archive.mDocument["Version"] = scene::kActorDocumentVersion;
        archive.mDocument["Scene"] = std::string{ file.GetStem().data(), file.GetStem().size() };
        archive.mDocument["PrefabRoot"] = record["ID"].as<core::u64>();
        archive.mDocument["Objects"] = expanded["Objects"];
        archive.mDocument["Materials"] = expanded["Materials"];

        asset::Prefab prefab{ file.GetStem() };
        prefab.SetContents( eastl::move( archive ) );
        prefab.Serialize( file );
        state.mOpen.mPrefab.Request( file );
    }

    static auto PlaceNow( EditorState &state, const filesystem::Path &file ) -> void {
        asset::Prefab prefab{};
        prefab.Deserialize( file );

        if ( auto *instance{ prefab.Instantiate( *state.mActiveScene ) } ) {
            RecordCreatedActor( state, *instance );
            state.SelectEntity( instance );
        }
    }

    // The copies of a prefab that older editors placed.
    static auto FindCopies( const scene::World &world, const filesystem::Path &file ) -> eastl::vector<core::u64> {
        eastl::vector<core::u64> copies{};

        for ( const auto [entity, instance, tag]: world.GetRegistry().view<const scene::PrefabInstanceComponent, const scene::TagComponent>().each() ) {
            if ( !instance.IsLinked() && instance.GetSourcePath() == file && PrefabEditing::FindRoot( world, tag.GetGuid() ) == tag.GetGuid() ) {
                copies.push_back( tag.GetGuid() );
            }
        }

        return copies;
    }

    static auto LinkCopiesNow( EditorState &state, const filesystem::Path &file ) -> void {
        auto &world{ *state.mActiveScene };
        const auto copies{ FindCopies( world, file ) };

        if ( copies.empty() ) {
            return;
        }

        const auto prefab{ scene::PrefabFiles::Get().Load( file ) };
        auto before{ CaptureActors( world, copies ) };
        auto after{ before };
        after.mArchive.mDocument.reset( yaml::Clone( before.mArchive.mDocument ) );

        for ( const auto &object: after.mArchive.mDocument["Objects"] ) {
            scene::LinkPrefabCopy( object, *prefab );
        }

        SetText( after );
        Replace( state, before, after );
        state.mUndo.Push( state, MKT_LOC( "undo_link_copies" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
    }

    auto PrefabEditing::FindRoot( const scene::World &world, const core::u64 actor ) -> core::u64 {
        core::u64 root{};

        for ( auto id{ actor }; id != 0; ) {
            const auto *current{ world.FindByID( id ) };

            if ( !current ) {
                break;
            }

            // A copy that older editors placed doesn't count when it is in one that is linked, or the other way round.
            if ( const auto *instance{ GetInstance( world, id ) }; instance && ( instance->IsLinked() || root == 0 ) ) {
                root = id;
            }

            id = current->GetComponent<scene::RelationComponent>().GetParent().value_or( 0 );
        }

        return root;
    }

    auto PrefabEditing::Update( EditorState &state ) -> void {
        // What was asked for may ask again.
        auto requests{ eastl::exchange( mRequests, {} ) };

        if ( !state.mActiveScene || state.mRuntimeActive ) {
            return;
        }

        for ( const auto &request: requests ) {
            try {
                request( state );
            } catch ( const std::exception &error ) {
                engine::RuntimeConsole::Get()->Error( error.what() );
            }
        }

        const auto now{ Clock::now() };
        const bool isNew{ mWorld != state.mActiveScene || mUndoVersion != state.mUndo.GetVersion() };
        const bool isEditing{ ImGui::IsAnyItemActive() || ImGui::IsMouseDown( ImGuiMouseButton_Left ) };

        // Replacing actors in the middle of a drag would end it.
        if ( isEditing || ( !isNew && requests.empty() && now - mFollowed < kFollowInterval ) ) {
            return;
        }

        mWorld = state.mActiveScene;
        mUndoVersion = state.mUndo.GetVersion();
        mFollowed = now;
        ( void )scene::PrefabFiles::Get().ForgetChanged();

        try {
            FollowFiles( state );
        } catch ( const std::exception &error ) {
            engine::RuntimeConsole::Get()->Error( error.what() );
        }
    }

    auto PrefabEditing::IsUpToDate( const scene::PrefabInstanceComponent &instance ) -> bool {
        const auto &file{ instance.GetSourcePath() };
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( file.GetPathTyped<std::filesystem::path>(), error ) };

        // Without a file it stays as it is.
        if ( error ) {
            return true;
        }

        const std::string name{ file.GetC_Str() };

        if ( const auto found{ mUnreadable.find( name ) }; found != mUnreadable.end() && found->second == written ) {
            return true;
        }

        try {
            return scene::PrefabFiles::Get().Load( file )->mRevision == instance.GetRevision() && instance.GetMissing().empty();
        } catch ( const std::exception &problem ) {
            engine::RuntimeConsole::Get()->Error( problem.what() );
            mUnreadable.insert_or_assign( name, written );
            return true;
        }
    }

    auto PrefabEditing::FollowFiles( EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();
        auto &world{ *state.mActiveScene };
        eastl::vector<core::u64> outdated{};

        for ( const auto [entity, instance, tag]: std::as_const( world ).GetRegistry().view<const scene::PrefabInstanceComponent, const scene::TagComponent>().each() ) {
            if ( instance.IsLinked() && !IsUpToDate( instance ) ) {
                outdated.push_back( FindRoot( world, tag.GetGuid() ) );
            }
        }

        if ( outdated.empty() ) {
            return;
        }

        // What they have for themselves stays. This is no step to undo: the file changed, not the scene.
        const auto before{ CaptureActors( world, outdated ) };
        Replace( state, before, Rebuild( world, before ) );
        mPlaced = {};
    }

    auto PrefabEditing::Refresh( const EditorState &state, const core::u64 root ) -> void {
        MKT_BEGIN_PROFILER();
        const auto &world{ *state.mActiveScene };
        const auto &instance{ *GetInstance( world, root ) };

        mPlaced = {
            .mRoot = root,
            .mFile = instance.GetSourcePath(),
            .mName = eastl::string{ instance.GetSourcePath().GetStem() },
            .mIsLinked = instance.IsLinked(),
            .mIsMissing = !instance.GetSourcePath().Exists(),
        };

        if ( !mPlaced.mIsLinked ) {
            mPlaced.mCount = FindCopies( world, mPlaced.mFile ).size();
            return;
        }

        try {
            const auto prefab{ scene::PrefabFiles::Get().Load( mPlaced.mFile ) };

            if ( const auto base{ std::as_const( prefab->mRoot )["PrefabInstanceComponent"] } ) {
                mPlaced.mBase = filesystem::Path{ base["PrefabPath"].as<std::string>( "" ).c_str() }.GetStem();
            }
        } catch ( const std::exception & ) {
            mPlaced.mIsMissing = true;
        }

        for ( const auto [entity, other]: world.GetRegistry().view<const scene::PrefabInstanceComponent>().each() ) {
            mPlaced.mCount += other.IsLinked() && other.GetSourcePath() == mPlaced.mFile ? 1 : 0;
        }

        // While a game runs, everything in it moves.
        if ( state.mRuntimeActive ) {
            return;
        }

        try {
            const auto snapshot{ CaptureOne( world, root ) };
            mPlaced.mChanges = scene::FindPrefabChanges( snapshot.mArchive.mDocument["Objects"][0], scene::GetMaterialFiles( snapshot.mArchive, GetOwner( world ) ) );
        } catch ( const std::exception & ) {
            mPlaced.mIsMissing = true;
        }
    }

    auto PrefabEditing::Find( EditorState &state, const scene::Actor &actor ) -> const PlacedPrefab * {
        if ( !state.mActiveScene ) {
            return nullptr;
        }

        const auto root{ FindRoot( *state.mActiveScene, GetGuid( actor ) ) };

        if ( root == 0 ) {
            return nullptr;
        }

        const auto start{ Clock::now() };
        const auto interval{ eastl::max<Clock::duration>( kCompareInterval, mPlacedCost * kCompareShare ) };

        if ( mPlaced.mRoot != root || mPlacedVersion != state.mUndo.GetVersion() || start - mPlacedTime >= interval ) {
            Refresh( state, root );
            mPlacedVersion = state.mUndo.GetVersion();
            mPlacedTime = Clock::now();
            mPlacedCost = mPlacedTime - start;
        }

        return &mPlaced;
    }

    auto PrefabEditing::TakeBack( const core::u64 root, std::vector<scene::PrefabChange> changes ) -> void {
        mRequests.push_back( [root, changes = std::move( changes )]( EditorState &state ) {
            auto before{ CaptureOne( *state.mActiveScene, root ) };

            if ( before.IsEmpty() ) {
                return;
            }

            auto after{ Rebuild( *state.mActiveScene, before, [&changes]( const yaml::Node &collapsed ) { scene::RevertPrefabChanges( collapsed, changes ); } ) };
            Replace( state, before, after );
            state.mUndo.Push( state, MKT_LOC( "undo_take_back" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }

    auto PrefabEditing::Apply( const core::u64 root, std::vector<scene::PrefabChange> changes ) -> void {
        mRequests.push_back( [root, changes = std::move( changes )]( EditorState &state ) { ApplyNow( state, root, changes ); } );
    }

    auto PrefabEditing::LinkCopies( const filesystem::Path &file ) -> void {
        mRequests.push_back( [file]( EditorState &state ) { LinkCopiesNow( state, file ); } );
    }

    auto PrefabEditing::Save( const core::u64 actor, const filesystem::Path &file ) -> void {
        mRequests.push_back( [actor, file]( EditorState &state ) { SaveNow( state, actor, file, false ); } );
    }

    auto PrefabEditing::SaveVariant( const core::u64 actor, const filesystem::Path &file ) -> void {
        mRequests.push_back( [actor, file]( EditorState &state ) { SaveNow( state, actor, file, true ); } );
    }

    auto PrefabEditing::MakeVariant( const filesystem::Path &prefab ) -> void {
        mRequests.push_back( [prefab]( EditorState &state ) { MakeVariantNow( state, prefab ); } );
    }

    auto PrefabEditing::Place( const filesystem::Path &prefab ) -> void {
        mRequests.push_back( [prefab]( EditorState &state ) { PlaceNow( state, prefab ); } );
    }

    auto GetLeavePrefabLabel( const EditorState &state ) -> eastl::string {
        const auto &back{ state.mOpenPrefab.mBack };
        return back.empty() ? MKT_LOC( "prefab_back_to_scene" ) : string::Format( fmt::runtime( MKT_LOC( "prefab_back_to" ).c_str() ), back );
    }
}// namespace mikoto::editor
