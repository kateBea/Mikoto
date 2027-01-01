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

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Game/GameSaves.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto RequireSlot( const eastl::string_view slot ) -> eastl::string_view {
        if ( !GameSaves::IsValidSlot( slot ) ) {
            ThrowScriptError( "a slot's name has up to 64 letters, digits, spaces and _ - . characters, with a letter or digit at both ends" );
        }

        return slot;
    }

    auto SaveGame::WriteText( const eastl::string_view slot, const eastl::string_view text ) -> bool {
        return GameSaves::Write( RequireSlot( slot ), text );
    }

    auto SaveGame::ReadText( const eastl::string_view slot ) -> eastl::string {
        return GameSaves::Read( RequireSlot( slot ) ).value_or( eastl::string{} );
    }

    auto SaveGame::Exists( const eastl::string_view slot ) -> bool {
        return GameSaves::Exists( RequireSlot( slot ) );
    }

    auto SaveGame::Delete( const eastl::string_view slot ) -> bool {
        return GameSaves::Delete( RequireSlot( slot ) );
    }

    auto SaveGame::GetSlots() -> eastl::string {
        eastl::string lines{};

        for ( const auto &slot: GameSaves::GetSlots() ) {
            lines += lines.empty() ? "" : "\n";
            lines += slot;
        }

        return lines;
    }

    auto SaveGame::GetTime( const eastl::string_view slot ) -> core::f64 {
        return GameSaves::GetTime( RequireSlot( slot ) );
    }

    auto SaveGame::TakePicture( const eastl::string_view slot ) -> void {
        GameSaves::TakePicture( RequireSlot( slot ) );
    }

    auto SaveGame::GetPicture( const eastl::string_view slot ) -> eastl::string {
        return eastl::string{ GameSaves::GetPicture( RequireSlot( slot ) ).GetC_Str() };
    }

}// namespace mikoto::scripting::api
