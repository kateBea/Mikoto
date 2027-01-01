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
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ranges>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <Application/AssistantAgents.hh>
#include <Application/EditorState.hh>

#include <Core/Profiler.hh>

#include <Filesystem/FileSystem.hh>

#include <Layers/EditorMcp.hh>

#include <Logging/Logger.hh>

#include <Mcp/McpPictures.hh>
#include <Mcp/McpProtocol.hh>

#include <Panels/AssistantPanel.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>

#include <Text/LocalizationService.hh>

// What the panel knows and does. AssistantPanelViews.cc draws it.

namespace mikoto::editor {
    static constexpr core::usize kTitleLength{ 48 };
    static constexpr std::string_view kChatsFolder{ "Chats" };
    static constexpr std::string_view kChatExtension{ ".json" };
    static constexpr std::string_view kMcpServerName{ "mikoto" };

    // The names of passes and images change when a graph is made again.
    static constexpr core::f64 kNamesInterval{ 2.0 };

    // The scene view must save its picture within this time, or its panel is hidden.
    static constexpr core::f64 kCaptureTimeout{ 10.0 };
    static constexpr core::i32 kPictureWidth{ 1280 };

    // Chat entries keep std::string: they are written to and read from JSON as is.
    static auto ToView( const std::string &text ) -> eastl::string_view {
        return { text.data(), text.size() };
    }

    using EntryKind = acp::ChatEntry::Kind;

    static constexpr eastl::array<core::cstr, 7> kEntryKindNames{ "user", "agent", "thought", "tool", "plan", "notice", "error" };

    static auto ToJson( const acp::ChatEntry &entry ) -> nlohmann::json {
        return {
            { "kind", kEntryKindNames[static_cast<core::usize>( entry.mKind )] },
            { "text", entry.mText },
            { "tool", entry.mToolId },
            { "toolKind", entry.mToolKind },
            { "status", entry.mStatus },
            { "detail", entry.mDetail },
            { "input", entry.mInput },
            { "time", entry.mTime },
        };
    }

    static auto FromJson( const nlohmann::json &json ) -> acp::ChatEntry {
        const auto kind{ mcp::GetMember<std::string>( json, "kind", "notice" ) };
        const auto found{ std::ranges::find( kEntryKindNames, std::string_view{ kind } ) };

        return {
            .mKind = found == kEntryKindNames.end() ? EntryKind::eNotice : static_cast<EntryKind>( found - kEntryKindNames.begin() ),
            .mText = mcp::GetMember<std::string>( json, "text", {} ),
            .mToolId = mcp::GetMember<std::string>( json, "tool", {} ),
            .mToolKind = mcp::GetMember<std::string>( json, "toolKind", {} ),
            .mStatus = mcp::GetMember<std::string>( json, "status", {} ),
            .mDetail = mcp::GetMember<std::string>( json, "detail", {} ),
            .mInput = mcp::GetMember<std::string>( json, "input", {} ),
            .mTime = mcp::GetMember<core::i64>( json, "time", 0 ),
        };
    }

    AssistantPanel::AssistantPanel( const AssistantPanelCreateInfo &info )
        : Panel{ "Assistant", "Assistant", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mMcp{ info.mMcp },
          mClient{ eastl::make_unique<acp::AcpClient>() } {
        mPanelIsVisible = false;
    }

    AssistantPanel::~AssistantPanel() {
        SaveChat();
    }

    auto AssistantPanel::GetCommand( const AssistantAgent agent ) const -> std::string {
        const auto &info{ GetAgentInfo( agent ) };
        const auto &commands{ mState->mMcpSettings.mAgentCommands };
        const auto custom{ eastl::find_if( commands.begin(), commands.end(), [&]( const auto &entry ) { return entry.first == info.mKey; } ) };

        return custom != commands.end() ? custom->second : std::string{ info.mCommand ? info.mCommand : "" };
    }

    auto AssistantPanel::SetCommand( const AssistantAgent agent, std::string command ) -> void {
        const auto &info{ GetAgentInfo( agent ) };
        auto &commands{ mState->mMcpSettings.mAgentCommands };
        const auto custom{ eastl::find_if( commands.begin(), commands.end(), [&]( const auto &entry ) { return entry.first == info.mKey; } ) };

        if ( custom != commands.end() ) {
            commands.erase( custom );
        }

        // Only changes from the default are kept, so new defaults reach everyone else.
        if ( command != ( info.mCommand ? info.mCommand : "" ) ) {
            commands.emplace_back( info.mKey, std::move( command ) );
        }
    }

    auto AssistantPanel::GetChatsFolder() const -> std::filesystem::path {
        const auto folder{ mMcp ? mMcp->GetAgentFolder() : std::filesystem::path{} };
        return folder.empty() ? folder : folder / kChatsFolder;
    }

    auto AssistantPanel::GetChatTitle() const -> std::string {
        for ( const auto &entry: mClient->GetEntries() ) {
            if ( entry.mKind == EntryKind::eUser ) {
                auto title{ entry.mText.substr( 0, entry.mText.find( '\n' ) ) };
                return title.size() > kTitleLength ? title.substr( 0, kTitleLength ) + "…" : title;
            }
        }

        return MKT_LOC( "assistant_panel_new_chat" ).c_str();
    }

    auto AssistantPanel::OnRender( core::f32 ) -> void {
        MKT_BEGIN_PROFILER();

        // The agent keeps working while the panel is closed.
        mClient->Update();
        UpdateCapture();

        if ( mClient->GetState() != mSavedState ) {
            // The choices of the session before go into a new one.
            if ( mSavedState == acp::AgentState::eStarting && mClient->GetState() == acp::AgentState::eReady ) {
                for ( const auto &[id, value]: mWantedOptions ) {
                    mClient->SetOption( id, value );
                }
            }

            // A finished turn is saved with its chat.
            mSavedState = mClient->GetState();
            SaveChat();
        }

        if ( !mQueuedPrompt.empty() && mCapturePath.empty() && mClient->GetState() == acp::AgentState::eReady ) {
            eastl::vector<acp::Picture> pictures{};

            for ( auto &picture: mPictures ) {
                pictures.push_back( eastl::move( picture.mPicture ) );
            }

            ( void )mClient->Prompt( mQueuedPrompt, pictures );
            mQueuedPrompt.clear();
            mPictures.clear();
        }

        // An agent that didn't start gives the message back, to be sent again.
        if ( !mQueuedPrompt.empty() && mClient->GetState() == acp::AgentState::eFailed ) {
            if ( mPrompt[0] == '\0' ) {
                eastl::copy_n( mQueuedPrompt.data(), glm::min( mQueuedPrompt.size(), mPrompt.size() - 1 ), mPrompt.data() );
            }

            mQueuedPrompt.clear();
        }

        if ( GetChatsFolder() != mChatsFolder ) {
            mChatsFolder = GetChatsFolder();
            RefreshChats();
        }

        if ( mPanelIsVisible ) {
            DrawWindow();
        }
    }

    auto AssistantPanel::UpdateNames() -> void {
        const auto now{ ImGui::GetTime() };

        if ( !mNames.empty() && now - mNamesTime < kNamesInterval ) {
            return;
        }

        mNamesTime = now;
        auto *system{ renderer::RenderSystem::GetPtr() };

        if ( !system ) {
            return;
        }

        core::u64 revision{};
        system->GetFrameGraphs().ForEach( [&]( const renderer::FrameGraph &graph ) {
            revision += graph.GetRevision();
        } );

        if ( revision == mNamesRevision ) {
            return;
        }

        mNamesRevision = revision;
        mNames.clear();
        system->GetFrameGraphs().ForEach( [&]( const renderer::FrameGraph &graph ) {
            const auto snapshot{ graph.MakeSnapshot() };

            for ( const auto &pass: snapshot.mPasses ) {
                mNames[pass.mName] = { .mKind = KnownName::Kind::ePass, .mPlace = pass.mName };

                if ( pass.mFile ) {
                    const filesystem::Path file{ pass.mFile };
                    mNames[eastl::string{ file.GetFilename() }] = { .mKind = KnownName::Kind::eFile, .mPlace = pass.mFile };
                }
            }

            // An image is shown at the pass that writes it.
            for ( const auto &resource: snapshot.mResources ) {
                if ( resource.mType == renderer::FGResourceType::eTexture && resource.mWriter != renderer::FGSnapshotResource::kNone && !mNames.contains( resource.mName ) ) {
                    mNames[resource.mName] = { .mKind = KnownName::Kind::eImage, .mPlace = snapshot.mPasses[resource.mWriter].mName };
                }
            }
        } );
    }

    auto AssistantPanel::UpdateCapture() -> void {
        if ( mCapturePath.empty() ) {
            return;
        }

        auto *renderer{ mState ? mState->mEditorRenderer : nullptr };
        auto *capture{ renderer ? renderer->GetCapture() : nullptr };

        if ( capture && !mIsCaptureAccepted ) {
            mIsCaptureAccepted = capture->RequestCapture( { .mFile = filesystem::Path{ mCapturePath } } );
        }

        if ( auto picture{ mIsCaptureAccepted ? mcp::ReadPicture( mCapturePath, kPictureWidth ) : eastl::nullopt } ) {
            mPictures.push_back( {
                .mName = MKT_LOC( "assistant_panel_picture_view" ),
                .mPicture = { .mData = std::move( picture->mData ) },
            } );
        }
        else if ( capture && ImGui::GetTime() - mCaptureTime < kCaptureTimeout ) {
            return;
        }
        else {
            MKT_CORE_LOGGER_WARN( "The scene view did not give the Assistant a picture. Its panel has to be open." );
        }

        std::error_code error{};
        std::filesystem::remove( mCapturePath, error );
        mCapturePath.clear();
        mIsCaptureAccepted = false;
    }

    auto AssistantPanel::AttachFile() -> void {
        const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "assistant_panel_picture_file" ).c_str(), "png,jpg,jpeg,bmp,tga" } } ) };

        if ( path.IsEmpty() ) {
            return;
        }

        if ( auto picture{ mcp::ReadPicture( path.GetPathTyped<std::filesystem::path>(), kPictureWidth ) } ) {
            mPictures.push_back( { .mName = eastl::string{ path.GetFilename() }, .mPicture = { .mData = std::move( picture->mData ) } } );
        }
        else {
            MKT_CORE_LOGGER_WARN( "'{}' could not be read as a picture.", path.GetC_Str() );
        }
    }

    auto AssistantPanel::GetSections() const -> eastl::vector<Section> {
        eastl::vector<Section> sections{};
        const auto entries{ mClient->GetEntries() };

        for ( core::usize index{}; index < entries.size(); ++index ) {
            const bool isTool{ entries[index].mKind == EntryKind::eTool };

            // Tool calls in a row are shown together.
            if ( isTool && index > 0 && entries[index - 1].mKind == EntryKind::eTool ) {
                ++sections.back().mCount;
            }
            else {
                sections.push_back( { .mFirst = index, .mCount = 1 } );
            }
        }

        return sections;
    }

    auto AssistantPanel::Send() -> void {
        const std::string text{ mPrompt.data() };

        if ( text.empty() ) {
            return;
        }

        const auto state{ mClient->GetState() };

        if ( state == acp::AgentState::eStopped || state == acp::AgentState::eFailed ) {
            if ( !StartAgent() ) {
                return;
            }
        }

        // Sent at once when a session waits, or as soon as the agent is ready.
        mQueuedPrompt = text;
        mPrompt.fill( '\0' );
    }

    auto AssistantPanel::StartAgent() -> bool {
        if ( mChatPath.empty() ) {
            const auto stamp{ std::chrono::system_clock::now().time_since_epoch().count() };
            mChatPath = GetChatsFolder().empty() ? std::filesystem::path{} : GetChatsFolder() / fmt::format( "{}{}", stamp, kChatExtension );
        }

        acp::AgentLaunch launch{ .mCommand = GetCommand( mAgent ) };
        const auto agentFolder{ mMcp ? mMcp->GetAgentFolder() : std::filesystem::path{} };
        launch.mFolder = agentFolder.empty() ? std::filesystem::current_path() : agentFolder.parent_path();

        // The agent reaches the editor through the MCP server, trusted with the session token.
        if ( mMcp && ( mMcp->IsRunning() || mMcp->Start() ) ) {
            launch.mHttpServers.push_back( {
                { "type", "http" },
                { "name", kMcpServerName },
                { "url", mMcp->GetEndpoint() },
                { "headers", nlohmann::json::array( { { { "name", "Authorization" }, { "value", fmt::format( "Bearer {}", mMcp->GetServer().GetSessionToken() ) } } } ) },
            } );
        }

        return mClient->Start( launch );
    }

    auto AssistantPanel::NewChat() -> void {
        SaveChat();
        mClient->Stop();
        mClient = eastl::make_unique<acp::AcpClient>();
        mChatPath.clear();
        mQueuedPrompt.clear();
        mPictures.clear();
        mHeights.clear();
        mShownEntries = 0;
        mSavedEntries = 0;
        mShowConnect = false;
        RefreshChats();
    }

    // Chats are named by the clock's count at the moment they began.
    static auto GetChatTime( const std::filesystem::path &path ) -> core::i64 {
        using Clock = std::chrono::system_clock;
        const auto name{ path.stem().string() };
        Clock::rep count{};
        ( void )std::from_chars( name.data(), name.data() + name.size(), count );
        return std::chrono::duration_cast<std::chrono::seconds>( Clock::duration{ count } ).count();
    }

    auto AssistantPanel::RefreshChats() -> void {
        mChats.clear();
        const auto folder{ GetChatsFolder() };
        std::error_code error{};

        if ( folder.empty() || !std::filesystem::is_directory( folder, error ) ) {
            return;
        }

        for ( const auto &file: std::filesystem::directory_iterator{ folder, error } ) {
            if ( file.path().extension() != kChatExtension ) {
                continue;
            }

            std::ifstream stream{ file.path(), std::ios::binary };

            try {
                const auto chat = nlohmann::json::parse( stream );
                mChats.push_back( {
                    .mPath = file.path(),
                    .mTitle = mcp::GetMember<std::string>( chat, "title", file.path().stem().string() ),
                    .mTime = GetChatTime( file.path() ),
                } );
            } catch ( const nlohmann::json::exception & ) {
            }
        }

        // Newest first: files are named by the time the chat began.
        eastl::sort( mChats.begin(), mChats.end(), []( const ChatFile &left, const ChatFile &right ) { return left.mPath.filename() > right.mPath.filename(); } );
    }

    auto AssistantPanel::SaveChat() -> void {
        const auto entries{ mClient ? mClient->GetEntries() : eastl::span<const acp::ChatEntry>{} };

        if ( mChatPath.empty() || entries.size() == mSavedEntries || eastl::none_of( entries.begin(), entries.end(), []( const auto &entry ) { return entry.mKind == EntryKind::eUser; } ) ) {
            return;
        }

        nlohmann::json list = nlohmann::json::array();

        for ( const auto &entry: entries ) {
            list.push_back( ToJson( entry ) );
        }

        const nlohmann::json chat{ { "agent", GetAgentInfo( mAgent ).mKey }, { "title", GetChatTitle() }, { "entries", std::move( list ) } };
        std::error_code error{};
        std::filesystem::create_directories( mChatPath.parent_path(), error );
        std::ofstream file{ mChatPath, std::ios::binary | std::ios::trunc };
        file << chat.dump( 1 );

        if ( file ) {
            mSavedEntries = entries.size();
        }

        if ( eastl::none_of( mChats.begin(), mChats.end(), [&]( const ChatFile &known ) { return known.mPath == mChatPath; } ) ) {
            file.close();
            RefreshChats();
        }
    }

    auto AssistantPanel::OpenChat( const ChatFile &chat ) -> void {
        SaveChat();
        mClient->Stop();
        mShowConnect = false;

        std::ifstream stream{ chat.mPath, std::ios::binary };
        eastl::vector<acp::ChatEntry> entries{};

        try {
            const auto document = nlohmann::json::parse( stream );

            for ( const auto &entry: mcp::GetMember<nlohmann::json>( document, "entries", nlohmann::json::array() ) ) {
                entries.push_back( FromJson( entry ) );
            }

            const auto agent{ mcp::GetMember<std::string>( document, "agent", {} ) };

            for ( core::usize index{}; index < kAgents.size(); ++index ) {
                if ( agent == kAgents[index].mKey ) {
                    mAgent = static_cast<AssistantAgent>( index );
                }
            }
        } catch ( const nlohmann::json::exception & ) {
        }

        // A reopened chat continues in a new session of its agent, below the old messages.
        mClient = eastl::make_unique<acp::AcpClient>();
        mClient->SetEntries( eastl::move( entries ) );
        mChatPath = chat.mPath;
        mSavedEntries = mClient->GetEntries().size();
        mShownEntries = 0;
        mHeights.clear();
        mPictures.clear();
        mQueuedPrompt.clear();
    }

    auto AssistantPanel::ClearHistory() -> void {
        std::error_code error{};

        for ( const auto &chat: mChats ) {
            std::filesystem::remove( chat.mPath, error );
        }

        mChatPath.clear();
        mSavedEntries = 0;
        NewChat();
    }
}// namespace mikoto::editor
