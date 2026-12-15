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


#include <filesystem>
#include <string>

#include <imgui.h>

#include <fmt/format.h>

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/BehaviourFieldsEditor.hh>
#include <Application/ScriptableAssetEditor.hh>

namespace mikoto::editor {

    // Past this many name clashes ( "New Difficulty 1", "2", ... ) the creation gives up.
    static constexpr core::u32 kMaxNameAttempts{ 1000 };

    auto ScriptableAssetEditor::Open( const filesystem::Path &path ) -> void {
        if ( mDirty ) {
            Save();
        }

        mPath = path;
        mFile = scripting::ScriptableAssetFile::Load( path );
        mOpen = mFile.has_value();
        mDirty = false;
    }

    auto ScriptableAssetEditor::Save() -> void {
        if ( mFile && mFile->Save( mPath ) ) {
            mDirty = false;
        }
    }

    auto ScriptableAssetEditor::Draw() -> void {
        if ( !mOpen || !mFile ) {
            return;
        }

        const auto title{ fmt::format( "{}{}###ScriptableAssetEditor", mPath.GetFilename().data(), mDirty ? " *" : "" ) };

        if ( ImGui::Begin( title.c_str(), &mOpen ) ) {
            auto &catalog{ ScriptClassCatalog::Get() };
            catalog.Refresh();
            const auto *entry{ catalog.Find( mFile->mLanguage, mFile->mSource, mFile->mClassName ) };
            const auto className{ mFile->mClassName.empty() ? eastl::string{ mFile->mSource.GetStem() } : mFile->mClassName };

            ImGui::TextDisabled( "%s ( %s )", className.c_str(), scripting::GetScriptLanguageName( mFile->mLanguage ).data() );

            if ( !entry ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "behaviour_class_missing" ).c_str() );
            }
            else if ( auto fields{ BehaviourFieldsEditor::Draw( entry->mSchema, mFile->mFields, nullptr ) } ) {
                mFile->mFields = eastl::move( *fields );
                mDirty = true;
            }

            ImGui::Separator();
            ImGui::BeginDisabled( !mDirty );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "scriptable_asset_save" ).c_str() ) ) {
                Save();
            }

            ImGui::EndDisabled();
        }

        ImGui::End();

        // Closing the window keeps the edits, as switching to another asset does.
        if ( !mOpen && mDirty ) {
            Save();
        }
    }

    auto ScriptableAssetEditor::Create( const ScriptClassEntry &entry, const filesystem::Path &directory ) -> eastl::optional<filesystem::Path> {
        const auto folder{ directory.GetPathTyped<std::filesystem::path>() };
        const std::string baseName{ entry.mSchema.mFileName.empty() ? entry.mSchema.mClassName.c_str() : entry.mSchema.mFileName.c_str() };
        const std::string extension{ std::string{ "." } + scripting::kScriptableAssetExtension.data() };
        auto target{ folder / std::filesystem::u8path( baseName + extension ) };

        for ( core::u32 attempt{ 1 }; std::filesystem::exists( target ); ++attempt ) {
            if ( attempt > kMaxNameAttempts ) {
                return eastl::nullopt;
            }

            target = folder / std::filesystem::u8path( fmt::format( "{} {}{}", baseName, attempt, extension ) );
        }

        // Lua's class is its file, so only C# and C++ name the class.
        const scripting::ScriptableAssetFile file{
            .mLanguage = entry.mLanguage,
            .mSource = entry.mSource,
            .mClassName = entry.mLanguage == scripting::ScriptLanguage::eLua ? eastl::string{} : entry.mSchema.mClassName,
            .mFields = entry.mSchema.GetDefaults(),
        };

        const filesystem::Path path{ target };
        return file.Save( path ) ? eastl::optional<filesystem::Path>{ path } : eastl::nullopt;
    }

    auto ScriptableAssetEditor::DrawCreateMenu( const filesystem::Path &directory ) -> eastl::optional<filesystem::Path> {
        if ( !ImGui::BeginMenu( imgui::widget::LocalizedLabel( "content_browser_scriptable_asset" ).c_str() ) ) {
            return eastl::nullopt;
        }

        auto &catalog{ ScriptClassCatalog::Get() };
        catalog.Refresh();
        eastl::optional<filesystem::Path> created{};
        bool any{};

        for ( const auto &entry: catalog.GetClasses() ) {
            if ( entry.mSchema.mKind != scripting::BehaviourClassKind::eScriptableAsset || entry.mSchema.mMenu.empty() ) {
                continue;
            }

            any = true;

            if ( ImGui::MenuItem( entry.mSchema.mMenu.c_str() ) ) {
                created = Create( entry, directory );

                if ( created ) {
                    Open( *created );
                }
            }
        }

        if ( !any ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "content_browser_scriptable_asset_none" ).c_str() );
        }

        ImGui::EndMenu();
        return created;
    }

}// namespace mikoto::editor
