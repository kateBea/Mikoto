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

#include <exception>
#include <string>
#include <utility>
#include <vector>

#include <EASTL/algorithm.h>
#include <EASTL/memory.h>
#include <EASTL/utility.h>

#include <Application/ActorMultiEdit.hh>
#include <Application/EditorState.hh>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

#include <Engine/RuntimeConsole.hh>

#include <Scene/PrefabLinks.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // The materials of an archive, told apart by where they are in memory: some have no file yet.
    static auto NameMaterials( const scene::ActorArchive &archive ) -> std::vector<std::string> {
        std::vector<std::string> names{};

        for ( const auto &material: archive.mMaterials ) {
            names.push_back( std::to_string( reinterpret_cast<std::uintptr_t>( material.GetPtr() ) ) );
        }

        return names;
    }

    // Calls visit with each record below, and each one below those.
    template<typename Visit>
    static auto VisitRecords( const yaml::Node &records, Visit &&visit ) -> void {
        if ( !records || !records.IsSequence() ) {
            return;
        }

        for ( const auto &record: records ) {
            visit( record );
            VisitRecords( record["Children"], visit );
        }
    }

    static auto FindRecord( const ActorSnapshot &snapshot, const u64 actor ) -> yaml::Node {
        yaml::Node found{};
        VisitRecords( std::as_const( snapshot.mArchive.mDocument )["Objects"], [&]( const yaml::Node &record ) {
            if ( record["ID"].as<u64>( 0 ) == actor ) {
                found.reset( record );
            }
        } );

        return found;
    }

    // The others as they are after the edit. Empty when it has nothing to do with them.
    static auto MakeEdited( const ActorMultiEdit::Edit &edit, const ActorSnapshot &others ) -> ActorSnapshot {
        auto result{ others };
        result.mArchive.mDocument.reset( yaml::Clone( others.mArchive.mDocument ) );
        const auto before{ FindRecord( edit.mBefore, edit.mActor ) };
        const auto after{ FindRecord( edit.mAfter, edit.mActor ) };

        if ( !before.IsMap() || !after.IsMap() ) {
            return {};
        }

        auto &materials{ result.mArchive.mMaterials };
        const scene::ActorEdit copied{
            .mBefore = before,
            .mAfter = after,
            .mMaterialsBefore = NameMaterials( edit.mBefore.mArchive ),
            .mMaterialsAfter = NameMaterials( edit.mAfter.mArchive ),
            .mFindMaterial = [&]( const u32 number ) {
                const auto &material{ edit.mAfter.mArchive.mMaterials.at( number ) };
                auto *found{ eastl::find_if( materials.begin(), materials.end(), [&material]( const auto &candidate ) { return candidate.GetPtr() == material.GetPtr(); } ) };

                if ( found == materials.end() ) {
                    materials.push_back( material );
                    found = materials.end() - 1;
                }

                return static_cast<u32>( found - materials.begin() );
            },
        };

        bool isChanged{};
        VisitRecords( std::as_const( result.mArchive.mDocument )["Objects"], [&]( const yaml::Node &record ) {
            if ( eastl::find( edit.mOthers.begin(), edit.mOthers.end(), record["ID"].as<u64>( 0 ) ) != edit.mOthers.end() ) {
                isChanged |= scene::CopyActorEdit( copied, record );
            }
        } );

        if ( !isChanged ) {
            return {};
        }

        const auto text{ YamlParser::Write( result.mArchive.mDocument ) };
        result.mText.assign( text.data(), text.size() );
        return result;
    }

    auto ActorMultiEdit::Queue( Edit edit ) -> void {
        mEdits.push_back( eastl::move( edit ) );
    }

    auto ActorMultiEdit::Update( EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();

        for ( auto &edit: eastl::exchange( mEdits, {} ) ) {
            if ( !state.mActiveScene || !state.mUndo.IsRecording() ) {
                continue;
            }

            auto &world{ *state.mActiveScene };
            auto before{ CaptureActors( world, edit.mOthers ) };
            ActorSnapshot after{};

            try {
                after = MakeEdited( edit, before );

                if ( !after.IsEmpty() ) {
                    ReplaceActors( world, before, after );
                    state.ValidateSelection();
                    state.RefreshSelection();
                }
            } catch ( const std::exception &error ) {
                after = {};
                engine::RuntimeConsole::Get()->Error( error.what() );
            }

            state.mUndo.BeginTransaction( state, edit.mLabel );
            state.mUndo.Push( state, edit.mLabel, eastl::make_unique<ActorSnapshotCommand>( eastl::move( edit.mBefore ), eastl::move( edit.mAfter ) ) );

            if ( !after.IsEmpty() ) {
                state.mUndo.Push( state, edit.mLabel, eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
            }

            state.mUndo.EndTransaction( state );
        }
    }
}// namespace mikoto::editor
