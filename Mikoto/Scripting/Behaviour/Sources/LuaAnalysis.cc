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

#include <fstream>
#include <iterator>
#include <utility>

#include <Scripting/Behaviour/LuaAnalysis.hh>

namespace mikoto::scripting {

    auto ReadScript( const std::filesystem::path &path ) -> std::optional<std::string> {
        std::ifstream stream{ path, std::ios::binary };
        std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        return stream ? std::optional{ std::move( text ) } : std::nullopt;
    }

    auto GetModuleName( const std::filesystem::path &path ) -> std::string {
        const auto utf8{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( utf8.data() ), utf8.size() };
    }

    auto ScriptFiles::SetEdited( const Luau::ModuleName &name, std::string text ) -> void {
        mEdited = name;
        mText = std::move( text );
    }

    auto ScriptFiles::readSource( const Luau::ModuleName &name ) -> std::optional<Luau::SourceCode> {
        auto text{ name == mEdited ? std::optional{ mText } : ReadScript( std::filesystem::u8path( name ) ) };

        if ( !text ) {
            return std::nullopt;
        }

        return Luau::SourceCode{ std::move( *text ), Luau::SourceCode::Module };
    }

    CheckSettings::CheckSettings() {
        mConfig.mode = Luau::Mode::Nonstrict;
    }

    auto CheckSettings::getConfig( const Luau::ModuleName &, const Luau::TypeCheckLimits & ) const -> const Luau::Config & {
        return mConfig;
    }

}// namespace mikoto::scripting
