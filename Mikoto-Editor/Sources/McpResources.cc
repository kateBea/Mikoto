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


#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <EASTL/algorithm.h>

#include <fmt/chrono.h>
#include <fmt/format.h>

#include <Layers/EditorContext.hh>
#include <Layers/EditorMcp.hh>

#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    // Deployed beside the editor by its CMake resources target.
    static constexpr std::string_view kDocsFolder{ "Resources/Editor/Assistant/Docs" };
    static constexpr std::string_view kMemoryFile{ "AgentMemory.md" };
    static constexpr std::string_view kInstructionsFile{ "AgentInstructions.md" };
    static constexpr std::string_view kEngineSkillsFolder{ "Resources/Editor/Assistant/Skills" };
    static constexpr std::string_view kProjectSkillsFolder{ "Skills" };
    static constexpr std::string_view kSkillFile{ "SKILL.md" };
    static constexpr std::string_view kDescriptionKey{ "description:" };

    // Memory grows by appends; past this the agent is told to summarize it.
    static constexpr std::uintmax_t kMemoryNoticeBytes{ 64 * 1024 };

    static auto ReadFile( const std::filesystem::path& path ) -> eastl::optional<std::string> {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            return eastl::nullopt;
        }

        std::ostringstream text{};
        text << file.rdbuf();
        return text.str();
    }

    static auto RegisterDocument( Catalog& catalog, const std::string_view uri, const std::string_view title, const std::string_view description, const std::string_view file ) -> void {
        catalog.Register( Resource{
            .mUri = std::string{ uri },
            .mName = std::string{ file },
            .mTitle = std::string{ title },
            .mDescription = std::string{ description },
            .mRead = [path = std::filesystem::path{ kDocsFolder } / file]() { return ReadFile( path ); },
        } );
    }

    // The description line of a skill's front matter, as Claude's skills write it.
    static auto GetSkillDescription( const std::string& text ) -> std::string {
        std::istringstream lines{ text };

        for ( std::string line{}; std::getline( lines, line ); ) {
            if ( line.starts_with( kDescriptionKey ) ) {
                const auto start{ line.find_first_not_of( ' ', kDescriptionKey.size() ) };
                return start == std::string::npos ? std::string{} : line.substr( start );
            }
        }

        return "A skill: instructions for one kind of task.";
    }

    // Skill folders, each with a SKILL.md; a project's skill replaces the engine's of the same name.
    static auto ListSkills( const std::filesystem::path& projectFolder ) -> eastl::vector<Resource> {
        eastl::vector<Resource> skills{};
        std::error_code error{};

        for ( const auto& root: { projectFolder.empty() ? std::filesystem::path{} : projectFolder / kProjectSkillsFolder, std::filesystem::path{ kEngineSkillsFolder } } ) {
            if ( root.empty() || !std::filesystem::is_directory( root, error ) ) {
                continue;
            }

            for ( const auto& folder: std::filesystem::directory_iterator{ root, error } ) {
                const auto file{ folder.path() / kSkillFile };
                const auto name{ folder.path().filename().string() };
                const auto uri{ fmt::format( "mikoto://skills/{}", name ) };
                const auto text{ ReadFile( file ) };

                if ( !text || eastl::find_if( skills.begin(), skills.end(), [&]( const Resource& skill ) { return skill.mUri == uri; } ) != skills.end() ) {
                    continue;
                }

                skills.push_back( Resource{
                    .mUri = uri,
                    .mName = name,
                    .mTitle = fmt::format( "Skill: {}", name ),
                    .mDescription = GetSkillDescription( *text ),
                    .mRead = [file]() { return ReadFile( file ); },
                } );
            }
        }

        return skills;
    }

    auto RegisterResources( Catalog& catalog, EditorContext& context ) -> void {
        RegisterDocument( catalog, "mikoto://docs/scripting", "Scripting guide",
            "How behaviours, components, input, physics and coroutines work in C#, Lua and C++ scripts.", "Scripting.md" );
        RegisterDocument( catalog, "mikoto://docs/scripting-api", "Scripting API reference",
            "Every scripting class, method and property, generated from the API description.", "ScriptingApi.md" );
        RegisterDocument( catalog, "mikoto://docs/features", "Engine features",
            "What the engine and editor offer, by area.", "FEATURE.md" );

        const auto projectFile{ [&context]( const std::string_view name ) -> eastl::optional<std::string> {
            const auto folder{ context.mMcp ? context.mMcp->GetAgentFolder() : std::filesystem::path{} };
            return folder.empty() ? eastl::nullopt : ReadFile( folder / name );
        } };

        catalog.Register( Resource{
            .mUri = "mikoto://project/instructions",
            .mName = std::string{ kInstructionsFile },
            .mTitle = "Project instructions",
            .mDescription = "What the project's authors want agents to know ( .mikoto/AgentInstructions.md ).",
            .mRead = [projectFile]() { return projectFile( kInstructionsFile ); },
        } );

        catalog.Register( Resource{
            .mUri = "mikoto://project/agent-memory",
            .mName = std::string{ kMemoryFile },
            .mTitle = "Agent memory",
            .mDescription = "Notes agents kept about this project across sessions ( .mikoto/AgentMemory.md ). Read it at the start of a task.",
            .mRead = [projectFile]() { return projectFile( kMemoryFile ).value_or( std::string{ "No notes yet." } ); },
        } );

        catalog.Register( ResourceProvider{ [&context]() {
            return ListSkills( context.mMcp ? context.mMcp->GetAgentFolder() : std::filesystem::path{} );
        } } );

        catalog.Register( Tool{
            .mName = "agent_memory_append",
            .mTitle = "Remember a note",
            .mDescription = "Appends a dated note to the project's agent memory ( .mikoto/AgentMemory.md ), which the user can read and edit. Keep notes short and durable: conventions, decisions, where things are.",
            .mGroup = "Session",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .String( "note", "The note, one or a few lines of Markdown.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto folder{ context.mMcp ? context.mMcp->GetAgentFolder() : std::filesystem::path{} };
                const auto note{ call.Get<std::string>( "note", {} ) };

                if ( folder.empty() || note.empty() ) {
                    call.Finish( ToolResult::Error( folder.empty() ? "No project is open." : "The note is empty." ) );
                    return;
                }

                std::error_code error{};
                std::filesystem::create_directories( folder, error );
                const auto path{ folder / kMemoryFile };
                std::ofstream file{ path, std::ios::binary | std::ios::app };
                file << fmt::format( "\n- {:%Y-%m-%d} ( {} ): {}\n", std::chrono::system_clock::now(), call.GetClient(), note );

                if ( !file ) {
                    call.Finish( ToolResult::Error( fmt::format( "Cannot write {}.", path.string() ) ) );
                    return;
                }

                file.close();
                const auto size{ std::filesystem::file_size( path, error ) };
                call.Finish( ToolResult::Text( size > kMemoryNoticeBytes ? "Noted. The memory is getting long: summarize it for the user to tidy." : "Noted." ) );
            },
        } );
    }
}// namespace mikoto::editor::mcp
