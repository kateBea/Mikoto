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


#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <EASTL/sort.h>

#include <fmt/format.h>

#include <Filesystem/CacheDirectories.hh>

#include <Material/Material.hh>
#include <Material/Utility.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptBuilder.hh>
#include <Scripting/ScriptingService.hh>

#include <Application/AssetTemplates.hh>
#include <Application/BehaviourInspector.hh>
#include <Application/EditorState.hh>
#include <Application/FileUndo.hh>
#include <Application/ScriptClassCatalog.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpSceneAccess.hh>
#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i64 kDefaultFileCount{ 200 };
    static constexpr core::i64 kMaxFileCount{ 2000 };
    static constexpr std::uintmax_t kMaxTextBytes{ 512 * 1024 };
    static constexpr core::usize kMaxBuildOutput{ 16 * 1024 };
    static constexpr std::string_view kBehavioursKey{ "Behaviours" };

    static auto GetProjectFolder( const EditorContext& context ) -> std::filesystem::path {
        return context.mProject ? context.mProject->GetLocation().GetPathTyped<std::filesystem::path>().parent_path() : std::filesystem::path{};
    }

    static auto GetAssetsFolder( const EditorContext& context ) -> std::filesystem::path {
        return context.mProject ? context.mProject->GetAssetsDirectory().GetPathTyped<std::filesystem::path>() : std::filesystem::path{};
    }

    // A path inside the project folder, from one relative to it; empty when it would leave the folder.
    static auto ResolveInProject( const EditorContext& context, const std::string& relative, std::string& error ) -> std::filesystem::path {
        const auto root{ GetProjectFolder( context ) };

        if ( root.empty() ) {
            error = "No project is open.";
            return {};
        }

        const auto path{ ( root / std::filesystem::path{ relative } ).lexically_normal() };
        const auto inside{ path.lexically_relative( root ) };

        if ( relative.empty() || inside.empty() || *inside.begin() == ".." ) {
            error = fmt::format( "\"{}\" is not inside the project folder.", relative );
            return {};
        }

        return path;
    }

    static auto ToProjectPath( const EditorContext& context, const std::filesystem::path& path ) -> std::string {
        return path.lexically_relative( GetProjectFolder( context ) ).generic_string();
    }

    static auto ReadText( const std::filesystem::path& path ) -> eastl::optional<std::string> {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            return eastl::nullopt;
        }

        std::ostringstream text{};
        text << file.rdbuf();
        return text.str();
    }

    static auto IsInside( const std::filesystem::path& path, const std::filesystem::path& folder ) -> bool {
        const auto relative{ path.lexically_relative( folder ) };
        return !relative.empty() && *relative.begin() != "..";
    }

    /**
     * Writes a file as one undo step, as the Content Browser does: a file it replaces moves to the
     * trash, and the new one is recorded as a move out of the trash. Files outside Assets are
     * written without undo.
     */
    static auto WriteWithUndo( EditorContext& context, const std::filesystem::path& path, const std::string_view text, const std::string& label ) -> void {
        const auto assets{ GetAssetsFolder( context ) };
        auto& state{ *context.mEditorState };
        const bool undoable{ IsInside( path, assets ) && state.mUndo.IsRecording() };
        const auto refresh{ []() {} };

        state.mUndo.BeginTransaction( state, eastl::string{ label.c_str() } );

        try {
            std::filesystem::create_directories( path.parent_path() );
            std::filesystem::path replaced{};

            if ( undoable && std::filesystem::exists( path ) ) {
                replaced = MakeTrashPath( assets, path );
                MoveItem( path, replaced );
                state.mUndo.Push( state, eastl::string{ label.c_str() }, eastl::make_unique<MoveFileCommand>( path, replaced, refresh ) );
            }

            std::ofstream file{ path, std::ios::binary | std::ios::trunc };
            file.write( text.data(), static_cast<std::streamsize>( text.size() ) );

            if ( !file ) {
                throw std::runtime_error{ fmt::format( "Cannot write {}.", path.string() ) };
            }

            file.close();

            if ( undoable ) {
                // Trash folders are named by the clock: the new file's must differ from the replaced one's.
                auto trash{ MakeTrashPath( assets, path ) };

                while ( trash == replaced ) {
                    trash = MakeTrashPath( assets, path );
                }

                state.mUndo.Push( state, eastl::string{ label.c_str() }, eastl::make_unique<MoveFileCommand>( trash, path, refresh ) );
            }
        } catch ( ... ) {
            state.mUndo.EndTransaction( state );
            throw;
        }

        state.mUndo.EndTransaction( state );
    }

    // Live materials of the open scene read from this file read it again.
    static auto ReloadSceneMaterials( EditorContext& context, const std::filesystem::path& path ) -> core::usize {
        auto* world{ context.mEditorState ? context.mEditorState->mActiveScene : nullptr };
        core::usize reloaded{};

        if ( !world ) {
            return 0;
        }

        eastl::vector<material::IMaterial*> materials{};
        std::error_code error{};
        const auto file{ std::filesystem::weakly_canonical( path, error ) };

        for ( auto [entity, component]: world->GetRegistry().view<scene::MaterialComponent>().each() ) {
            auto handle{ component.GetMaterial() };
            auto* material{ handle.GetPtr() };

            if ( material && eastl::find( materials.begin(), materials.end(), material ) == materials.end() &&
                 std::filesystem::weakly_canonical( material::GetMaterialSourcePath( *material ).GetPathTyped<std::filesystem::path>(), error ) == file ) {
                materials.push_back( material );
            }
        }

        for ( auto* material: materials ) {
            material->Deserialize( filesystem::Path{ path } );
            ++reloaded;
        }

        return reloaded;
    }

    static auto RegisterFileTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "list_assets",
            .mTitle = "List assets",
            .mDescription = "Files under the project's Assets folder, as paths relative to the project folder, a page at a time.",
            .mGroup = "Assets",
            .mInputSchema = SchemaBuilder{}
                                .String( "folder", "A folder under Assets ( default: all of Assets )." )
                                .String( "extension", "Only files with this extension ( \".mktmtl\", \".cs\" )." )
                                .Integer( "offset", "Files to skip ( default 0 )." )
                                .Integer( "limit", "Files to return ( default 200, at most 2000 )." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto assets{ GetAssetsFolder( context ) };

                if ( assets.empty() ) {
                    call.Finish( ToolResult::Error( "No project is open." ) );
                    return;
                }

                const auto folder{ ( assets / call.Get<std::string>( "folder", {} ) ).lexically_normal() };
                const auto extension{ call.Get<std::string>( "extension", {} ) };
                std::error_code error{};

                if ( !IsInside( folder, assets ) && folder != assets.lexically_normal() ) {
                    call.Finish( ToolResult::Error( "The folder must be inside Assets." ) );
                    return;
                }

                eastl::vector<std::string> files{};

                for ( auto entry{ std::filesystem::recursive_directory_iterator{ folder, std::filesystem::directory_options::skip_permission_denied, error } };
                      entry != std::filesystem::recursive_directory_iterator{}; entry.increment( error ) ) {
                    if ( entry->is_directory() && filesystem::CacheDirectories::IsReserved( entry->path().filename() ) ) {
                        entry.disable_recursion_pending();
                        continue;
                    }

                    if ( entry->is_regular_file() && ( extension.empty() || entry->path().extension() == extension ) ) {
                        files.push_back( ToProjectPath( context, entry->path() ) );
                    }
                }

                eastl::sort( files.begin(), files.end() );

                const auto offset{ std::clamp<core::i64>( call.Get<core::i64>( "offset", 0 ), 0, static_cast<core::i64>( files.size() ) ) };
                const auto limit{ std::clamp<core::i64>( call.Get<core::i64>( "limit", kDefaultFileCount ), 1, kMaxFileCount ) };
                nlohmann::json page = nlohmann::json::array();

                for ( auto index{ offset }; index < std::min<core::i64>( offset + limit, static_cast<core::i64>( files.size() ) ); ++index ) {
                    page.push_back( files[static_cast<core::usize>( index )] );
                }

                call.Finish( ToolResult::Json( { { "total", files.size() }, { "offset", offset }, { "files", std::move( page ) } } ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "read_text_asset",
            .mTitle = "Read a text file",
            .mDescription = "A text file of the project: a script, a material, a UI document, a scene. Paths are relative to the project folder.",
            .mGroup = "Assets",
            .mInputSchema = SchemaBuilder{}
                                .String( "path", "The file, relative to the project folder.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                std::string error{};
                const auto path{ ResolveInProject( context, call.Get<std::string>( "path", {} ), error ) };
                std::error_code sizeError{};

                if ( path.empty() || !std::filesystem::is_regular_file( path ) ) {
                    call.Finish( ToolResult::Error( path.empty() ? error : "The file does not exist." ) );
                    return;
                }

                if ( std::filesystem::file_size( path, sizeError ) > kMaxTextBytes ) {
                    call.Finish( ToolResult::Error( "The file is larger than 512 KiB." ) );
                    return;
                }

                const auto text{ ReadText( path ) };

                if ( !text || text->find( '\0' ) != std::string::npos ) {
                    call.Finish( ToolResult::Error( "The file is not text." ) );
                    return;
                }

                call.Finish( ToolResult::Text( *text ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "write_text_asset",
            .mTitle = "Write a text file",
            .mDescription = "Creates or replaces a text file of the project ( a script, a UI document ). Under Assets it is one undo step; scripts rebuild by themselves.",
            .mGroup = "Assets",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .String( "path", "The file, relative to the project folder.", true )
                                .String( "text", "The whole content.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                std::string error{};
                const auto path{ ResolveInProject( context, call.Get<std::string>( "path", {} ), error ) };

                if ( path.empty() ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                WriteWithUndo( context, path, call.Get<std::string>( "text", {} ), MakeUndoLabel( fmt::format( "Write {}", path.filename().string() ) ) );
                call.Finish( ToolResult::Text( fmt::format( "Wrote {}.", ToProjectPath( context, path ) ) ) );
            },
        } );

        nlohmann::json types = nlohmann::json::array();

        for ( core::usize index{}; index < static_cast<core::usize>( NewAssetType::eCount ); ++index ) {
            const auto name{ GetNewAssetName( static_cast<NewAssetType>( index ) ) };
            types.push_back( std::string_view{ name.data(), name.size() } );
        }

        catalog.Register( Tool{
            .mName = "create_asset",
            .mTitle = "Create an asset",
            .mDescription = "Creates a file from the editor's template, as the Content Browser's Create menu does: materials, scripts, decals, UI documents. Scripts go to their language's folder. One undo step.",
            .mGroup = "Assets",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Property( "type", { { "type", "string" }, { "description", "What to create." }, { "enum", std::move( types ) } }, true )
                                .String( "path", "Where, relative to the project folder; the type's extension is added when missing ( \"Assets/Materials/Rust\" ).", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto typeName{ call.Get<std::string>( "type", {} ) };
                const auto type{ FindNewAssetType( eastl::string_view{ typeName.data(), typeName.size() } ) };
                std::string error{};
                auto path{ ResolveInProject( context, call.Get<std::string>( "path", {} ), error ) };

                if ( !type || path.empty() ) {
                    call.Finish( ToolResult::Error( type ? error : fmt::format( "Unknown type \"{}\".", typeName ) ) );
                    return;
                }

                if ( !path.has_extension() ) {
                    path += GetNewAssetExtension( *type );
                }

                // Scripts live in their language's folder, as the Content Browser puts them.
                if ( const auto language{ GetNewAssetLanguage( *type ) }; language != scripting::ScriptLanguage::eUnknown ) {
                    const auto scripts{ scripting::ScriptingService::Get()->GetScriptDirectory( language ).GetPathTyped<std::filesystem::path>() };

                    if ( !IsInside( path, scripts ) ) {
                        path = scripts / path.filename();
                    }
                }

                if ( std::filesystem::exists( path ) ) {
                    call.Finish( ToolResult::Error( fmt::format( "{} already exists.", ToProjectPath( context, path ) ) ) );
                    return;
                }

                std::filesystem::create_directories( path.parent_path() );
                CreateNewAsset( *type, filesystem::Path{ path } );

                auto& state{ *context.mEditorState };
                const auto assets{ GetAssetsFolder( context ) };

                if ( IsInside( path, assets ) ) {
                    const auto label{ MakeUndoLabel( fmt::format( "Create {}", path.filename().string() ) ) };
                    state.mUndo.Push( state, eastl::string_view{ label.data(), label.size() }, eastl::make_unique<MoveFileCommand>( MakeTrashPath( assets, path ), path, []() {} ) );
                }

                call.Finish( ToolResult::Text( fmt::format( "Created {}.", ToProjectPath( context, path ) ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "import_asset",
            .mTitle = "Import a file",
            .mDescription = "Copies a file or folder from this computer into the project's Assets, where the editor imports it ( models, textures, audio ).",
            .mGroup = "Assets",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .String( "source", "An absolute path on this computer.", true )
                                .String( "folder", "A folder under Assets ( default: Assets ).", false )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const std::filesystem::path source{ call.Get<std::string>( "source", {} ) };
                const auto assets{ GetAssetsFolder( context ) };
                const auto folder{ ( assets / call.Get<std::string>( "folder", {} ) ).lexically_normal() };
                std::error_code error{};

                if ( assets.empty() || !source.is_absolute() || !std::filesystem::exists( source ) ) {
                    call.Finish( ToolResult::Error( assets.empty() ? "No project is open." : "The source must be an absolute path that exists." ) );
                    return;
                }

                if ( !IsInside( folder, assets ) && folder != assets.lexically_normal() ) {
                    call.Finish( ToolResult::Error( "The folder must be inside Assets." ) );
                    return;
                }

                const auto target{ folder / source.filename() };

                if ( std::filesystem::exists( target ) ) {
                    call.Finish( ToolResult::Error( fmt::format( "{} already exists.", ToProjectPath( context, target ) ) ) );
                    return;
                }

                std::filesystem::create_directories( folder, error );
                std::filesystem::copy( source, target, std::filesystem::copy_options::recursive, error );

                if ( error ) {
                    call.Finish( ToolResult::Error( fmt::format( "Cannot copy: {}", error.message() ) ) );
                    return;
                }

                auto& state{ *context.mEditorState };
                const auto label{ MakeUndoLabel( fmt::format( "Import {}", source.filename().string() ) ) };
                state.mUndo.Push( state, eastl::string_view{ label.data(), label.size() }, eastl::make_unique<MoveFileCommand>( MakeTrashPath( assets, target ), target, []() {} ) );
                call.Finish( ToolResult::Text( fmt::format( "Imported as {}.", ToProjectPath( context, target ) ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "set_asset_fields",
            .mTitle = "Set asset fields",
            .mDescription = "Sets fields of a YAML asset ( a material .mktmtl, a decal ) by the keys read_text_asset shows; nested maps merge, unknown keys are refused. Materials in the open scene update. One undo step for the file.",
            .mGroup = "Assets",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .String( "path", "The asset, relative to the project folder.", true )
                                .Object( "fields", "New values, from the file's top level ( { \"Material\": { \"RoughnessFactor\": 0.3 } } ).", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                std::string error{};
                const auto path{ ResolveInProject( context, call.Get<std::string>( "path", {} ), error ) };
                const auto text{ path.empty() ? eastl::nullopt : ReadText( path ) };

                if ( !text ) {
                    call.Finish( ToolResult::Error( path.empty() ? error : "The file does not exist." ) );
                    return;
                }

                std::string updated{};

                try {
                    auto document{ core::YamlParser::Parse( *text ) };
                    MergeFields( document, call.Argument( "fields" ), path.filename().string() );
                    yaml::Emitter emitter{};
                    emitter << document;
                    updated = std::string{ emitter.c_str() } + "\n";
                } catch ( const std::exception& exception ) {
                    call.Finish( ToolResult::Error( exception.what() ) );
                    return;
                }

                WriteWithUndo( context, path, updated, MakeUndoLabel( fmt::format( "Edit {}", path.filename().string() ) ) );
                const auto reloaded{ ReloadSceneMaterials( context, path ) };
                call.Finish( ToolResult::Text( fmt::format( "Updated {}{}.", ToProjectPath( context, path ), reloaded ? fmt::format( "; {} materials in the scene reloaded", reloaded ) : std::string{} ) ) );
            },
        } );
    }

    static auto GetLanguageName( const scripting::ScriptLanguage language ) -> std::string_view {
        switch ( language ) {
            case scripting::ScriptLanguage::eCSharp: return "C#";
            case scripting::ScriptLanguage::eLua: return "Lua";
            case scripting::ScriptLanguage::eNative: return "C++";
            case scripting::ScriptLanguage::eUnknown: break;
        }

        return "unknown";
    }

    static auto DescribeSchema( const scripting::BehaviourSchema& schema ) -> nlohmann::json {
        nlohmann::json fields = nlohmann::json::array();

        for ( const auto& field: schema.mFields ) {
            const auto type{ scripting::GetFieldTypeName( field.mType ) };
            fields.push_back( {
                { "name", field.mName.c_str() },
                { "type", std::string_view{ type.data(), type.size() } },
                { "default", field.mDefault.c_str() },
                { "tooltip", field.mTooltip.c_str() },
            } );
        }

        return fields;
    }

    static auto ParseFields( const eastl::string& text ) -> nlohmann::json {
        try {
            auto fields = nlohmann::json::parse( text.c_str() );
            return fields.is_object() ? fields : nlohmann::json::object();
        } catch ( const nlohmann::json::parse_error& ) {
            return nlohmann::json::object();
        }
    }

    // The class a slot names: Lua's class is its file, so its name is the file's stem.
    static auto GetClassName( const scene::BehaviourSlot& slot ) -> std::string {
        return slot.mClassName.empty() ? std::string{ slot.mSource.GetStem().data(), slot.mSource.GetStem().size() } : std::string{ slot.mClassName.c_str() };
    }

    auto RegisterScriptTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "build_scripts",
            .mTitle = "Build the scripts",
            .mDescription = "Builds the project's C# and C++ scripts now and returns the compiler's errors and warnings. Lua needs no build: its syntax and types are checked. Scripts also rebuild by themselves when their files change.",
            .mGroup = "Scripting",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .Enum( "language", "Which scripts ( default all ).", { "all", "csharp", "cpp", "lua" } )
                                .Build(),
            .mHandler = []( ToolCall& call ) {
                using Language = scripting::ScriptBuilder::Language;
                const auto choice{ call.Get<std::string>( "language", "all" ) };
                eastl::vector<eastl::pair<Language, core::u64>> builds{};

                const eastl::pair<const char*, Language> languages[]{ { "csharp", Language::eCSharp }, { "cpp", Language::eNative }, { "lua", Language::eLua } };

                for ( const auto& [name, language]: languages ) {
                    // Without a Lua script there is nothing to check, and no result to wait for.
                    const bool empty{ language == Language::eLua && !scripting::ProjectScripts::GetLuaScriptsDirectory().Exists() };

                    if ( !empty && ( choice == "all" || choice == name ) ) {
                        auto& builder{ scripting::ScriptBuilder::Get( language ) };
                        builds.emplace_back( language, builder.GetBuildCount() );
                        builder.RequestBuild();
                    }
                }

                call.Wait( [builds]( ToolCall& waiting ) {
                    nlohmann::json results = nlohmann::json::array();
                    bool succeeded{ true };

                    for ( const auto& [language, before]: builds ) {
                        auto& builder{ scripting::ScriptBuilder::Get( language ) };

                        if ( builder.IsBuilding() || builder.GetBuildCount() == before ) {
                            return;
                        }

                        const auto& result{ *builder.GetLastResult() };
                        std::string output{ result.mOutput.c_str() };

                        if ( output.size() > kMaxBuildOutput ) {
                            output = "…" + output.substr( output.size() - kMaxBuildOutput );
                        }

                        succeeded &= result.mSucceeded;
                        results.push_back( {
                            { "language", std::string{ builder.GetName().data(), builder.GetName().size() } },
                            { "succeeded", result.mSucceeded },
                            { "seconds", result.mSeconds },
                            { "output", std::move( output ) },
                        } );
                    }

                    auto finished{ ToolResult::Json( std::move( results ) ) };
                    finished.mIsError = !succeeded;
                    waiting.Finish( std::move( finished ) );
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "list_script_classes",
            .mTitle = "List script classes",
            .mDescription = "The project's behaviour classes ( C#, C++, Lua and script graphs ) with their fields, as add_behaviour takes them.",
            .mGroup = "Scripting",
            .mHandler = []( ToolCall& call ) {
                auto& catalogue{ ScriptClassCatalog::Get() };
                catalogue.Refresh();
                nlohmann::json classes = nlohmann::json::array();

                for ( const auto& entry: catalogue.GetClasses() ) {
                    const auto kind{ scripting::GetBehaviourClassKindName( entry.mSchema.mKind ) };
                    classes.push_back( {
                        { "class", entry.mSchema.mClassName.c_str() },
                        { "kind", std::string_view{ kind.data(), kind.size() } },
                        { "language", GetLanguageName( entry.mLanguage ) },
                        { "source", entry.mSource.GetC_Str() },
                        { "fields", DescribeSchema( entry.mSchema ) },
                    } );
                }

                call.Finish( ToolResult::Json( std::move( classes ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "get_behaviours",
            .mTitle = "Read an actor's behaviours",
            .mDescription = "The script behaviours on an actor: class, language, whether enabled, the field values set on it and the class's fields with their defaults.",
            .mGroup = "Scripting",
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };
                std::string error{};

                if ( !world ) {
                    return;
                }

                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };

                if ( id == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                const auto& actor{ *world->FindByID( id ) };
                nlohmann::json behaviours = nlohmann::json::array();

                if ( actor.HasComponent<scene::BehaviourComponent>() ) {
                    auto& catalogue{ ScriptClassCatalog::Get() };
                    catalogue.Refresh();

                    for ( const auto& slot: actor.GetComponent<scene::BehaviourComponent>().GetSlots() ) {
                        const auto* entry{ catalogue.Find( slot.mLanguage, slot.mSource, slot.mClassName ) };
                        behaviours.push_back( {
                            { "id", slot.mId },
                            { "class", GetClassName( slot ) },
                            { "language", GetLanguageName( slot.mLanguage ) },
                            { "source", slot.mSource.GetC_Str() },
                            { "enabled", slot.mEnabled },
                            { "values", ParseFields( slot.mFields ) },
                            { "fields", entry ? DescribeSchema( entry->mSchema ) : nlohmann::json( "The class was not found: build the scripts." ) },
                        } );
                    }
                }

                call.Finish( ToolResult::Json( std::move( behaviours ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "add_behaviour",
            .mTitle = "Add a behaviour",
            .mDescription = "Adds a script behaviour to an actor, by class name as list_script_classes names it. One undo step.",
            .mGroup = "Scripting",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .String( "class", "The class ( for Lua, the file's name without extension ).", true )
                                .Enum( "language", "When classes of several languages share the name.", { "C#", "C++", "Lua" } )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                std::string error{};

                if ( !world ) {
                    return;
                }

                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };
                const auto className{ call.Get<std::string>( "class", {} ) };
                const auto language{ call.Get<std::string>( "language", {} ) };

                if ( id == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                auto& catalogue{ ScriptClassCatalog::Get() };
                catalogue.Refresh();
                eastl::vector<const ScriptClassEntry*> matches{};

                for ( const auto& entry: catalogue.GetClasses() ) {
                    const bool named{ entry.mSchema.mClassName == className.c_str() || entry.mSource.GetStem() == eastl::string_view{ className.data(), className.size() } };

                    if ( named && ( language.empty() || GetLanguageName( entry.mLanguage ) == language ) ) {
                        matches.push_back( &entry );
                    }
                }

                if ( matches.size() != 1 ) {
                    call.Finish( ToolResult::Error( matches.empty() ? fmt::format( "No script class is named \"{}\"; list_script_classes names them ( build the scripts first ).", className )
                                                                    : fmt::format( "{} classes are named \"{}\"; give the language.", matches.size(), className ) ) );
                    return;
                }

                auto& actor{ *world->FindByID( id ) };
                const RecordEdit edit{ .mLive = [&]() { BehaviourInspector::AddBehaviour( actor, *matches.front() ); } };

                if ( !EditActorRecords( *context.mEditorState, MakeUndoLabel( fmt::format( "Add {}", className ) ), eastl::span<const core::u64>{ &id, 1 }, edit, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                call.Finish( ToolResult::Text( fmt::format( "Added {} to {}.", className, GetActorPath( *world, id ) ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "set_behaviour_fields",
            .mTitle = "Set behaviour fields",
            .mDescription = "Sets field values of a behaviour on an actor, by field name as get_behaviours lists them. Actor fields take a GUID. One undo step.",
            .mGroup = "Scripting",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .Property( "behaviour", { { "description", "The behaviour: its id from get_behaviours, or its class name." }, { "anyOf", nlohmann::json::array( { { { "type", "integer" } }, { { "type", "string" } } } ) } }, true )
                                .Object( "values", "Field values by field name.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                std::string error{};

                if ( !world ) {
                    return;
                }

                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };

                if ( id == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                const auto behaviour = call.Argument( "behaviour" );
                const auto values = call.Argument( "values" );
                auto& catalogue{ ScriptClassCatalog::Get() };
                catalogue.Refresh();

                // The slot the reference names, for its class's field list.
                const scene::BehaviourSlot* slot{};
                const auto& actor{ *world->FindByID( id ) };

                if ( actor.HasComponent<scene::BehaviourComponent>() ) {
                    for ( const auto& candidate: actor.GetComponent<scene::BehaviourComponent>().GetSlots() ) {
                        if ( ( behaviour.is_number() && behaviour.get<core::u64>() == candidate.mId ) || ( behaviour.is_string() && behaviour.get<std::string>() == GetClassName( candidate ) ) ) {
                            slot = &candidate;
                            break;
                        }
                    }
                }

                if ( !slot || !values.is_object() ) {
                    call.Finish( ToolResult::Error( !slot ? "The actor has no such behaviour; get_behaviours lists them." : "values must be an object." ) );
                    return;
                }

                if ( const auto* entry{ catalogue.Find( slot->mLanguage, slot->mSource, slot->mClassName ) } ) {
                    for ( const auto& [name, value]: values.items() ) {
                        const auto& fields{ entry->mSchema.mFields };

                        if ( eastl::find_if( fields.begin(), fields.end(), [&]( const auto& field ) { return field.mName == name.c_str(); } ) == fields.end() ) {
                            call.Finish( ToolResult::Error( fmt::format( "{} has no field \"{}\".", GetClassName( *slot ), name ) ) );
                            return;
                        }
                    }
                }

                const auto slotId{ slot->mId };
                const RecordEdit edit{
                    .mRecords = [&]( yaml::Node objects ) {
                        for ( auto entry: FindActorRecord( objects, id )[kBehavioursKey] ) {
                            if ( entry["Id"].as<core::u64>() != slotId ) {
                                continue;
                            }

                            auto fields = nlohmann::json::parse( entry["Fields"].as<std::string>( "{}" ) );
                            fields.update( values );
                            entry["Fields"] = fields.dump();
                            return;
                        }

                        throw std::runtime_error{ "the behaviour is not in the actor's record" };
                    },
                };

                if ( !EditActorRecords( *context.mEditorState, MakeUndoLabel( fmt::format( "Edit {}", GetClassName( *slot ) ) ), eastl::span<const core::u64>{ &id, 1 }, edit, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                call.Finish( ToolResult::Text( "Set." ) );
            },
        } );
    }

    auto RegisterAssetTools( Catalog& catalog, EditorContext& context ) -> void {
        RegisterFileTools( catalog, context );
    }
}// namespace mikoto::editor::mcp
