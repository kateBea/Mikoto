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

#include <fmt/format.h>

#include <EASTL/string.h>

#include <Application/ActorClipboard.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

#include <Core/Profiler.hh>

#include <Engine/RuntimeConsole.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static auto ReportProblem( const cstr key, const eastl::string_view actor, const std::exception &problem ) -> void {
        engine::RuntimeConsole::Get()->Error( string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), actor, problem.what() ) );
    }

    auto ActorClipboard::IsEmpty() const -> bool {
        return mEntries.empty();
    }

    auto ActorClipboard::Copy( const EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !state.mActiveScene || state.mSelectedEntityIDs.empty() ) {
            return;
        }

        const auto &world{ *state.mActiveScene };
        mEntries.clear();

        for ( const auto id: GetTopmostActors( world, state.mSelectedEntityIDs ) ) {
            const auto &actor{ *world.FindByID( id ) };
            const auto &name{ actor.GetComponent<scene::TagComponent>().GetTag() };

            try {
                mEntries.push_back( {
                    .mName = name,
                    .mActors = world.CaptureHierarchy( actor ),
                    .mID = id,
                    .mParentID = actor.GetComponent<scene::RelationComponent>().GetParent().value_or( 0 ),
                } );
            } catch ( const std::exception &problem ) {
                ReportProblem( "actors_copy_failed", name, problem );
            }
        }
    }

    auto ActorClipboard::Cut( EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !state.mActiveScene || state.mSelectedEntityIDs.empty() ) {
            return;
        }

        Copy( state );
        eastl::vector<u64> copied{};

        for ( const auto &entry: mEntries ) {
            copied.push_back( entry.mID );
        }

        DeleteActors( state, copied );
    }

    auto ActorClipboard::Paste( EditorState &state ) const -> void {
        MKT_BEGIN_PROFILER();

        if ( !state.mActiveScene ) {
            return;
        }

        auto &world{ *state.mActiveScene };
        eastl::vector<u64> pasted{};

        for ( const auto &entry: mEntries ) {
            try {
                const auto *root{ world.InstantiateHierarchy( entry.mActors, entry.mParentID ? world.FindByID( entry.mParentID ) : nullptr ) };

                if ( root ) {
                    pasted.push_back( root->GetComponent<scene::TagComponent>().GetGuid() );
                }
            } catch ( const std::exception &problem ) {
                ReportProblem( "actors_paste_failed", entry.mName, problem );
            }
        }

        RecordCreatedActors( state, MKT_LOC( "editor_layer_paste" ), pasted );

        if ( !pasted.empty() ) {
            state.SelectEntities( pasted );
        }
    }
}// namespace mikoto::editor
