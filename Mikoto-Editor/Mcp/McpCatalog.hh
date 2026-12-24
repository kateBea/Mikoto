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


#ifndef MIKOTO_MCP_MCP_CATALOG_HH
#define MIKOTO_MCP_MCP_CATALOG_HH

#include <chrono>
#include <functional>
#include <string>
#include <string_view>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <nlohmann/json.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Mcp/McpProtocol.hh>

namespace mikoto::editor::mcp {

    /** What a tool may do; reported to agents as readOnlyHint and destructiveHint. */
    enum class ToolAccess : core::u8 {
        eRead,   /**< /< Reads the editor; never changes anything. */
        eWrite,  /**< /< Changes the project through undoable steps. */
        eExecute, /**< /< Runs something whose effects undo cannot take back ( Play, scripts, builds, files ). */
    };

    /** The content a tool call returns: text and images, with optional structured data. */
    struct ToolResult {
        nlohmann::json mContent{ nlohmann::json::array() };
        nlohmann::json mStructured{};
        bool mIsError{};

        MKT_NODISCARD static auto Text( std::string_view text ) -> ToolResult;
        MKT_NODISCARD static auto Error( std::string_view text ) -> ToolResult;

        /** Structured data, repeated as its JSON text for clients that read text only. */
        MKT_NODISCARD static auto Json( nlohmann::json value ) -> ToolResult;

        auto AddText( std::string_view text ) -> ToolResult&;
        auto AddImage( std::string base64, std::string_view mimeType ) -> ToolResult&;

        MKT_NODISCARD auto ToJson() const -> nlohmann::json;
    };

    class ToolCall;

    /** Called once a frame for a call that waits; finishes the call when its work is done. */
    using ToolPoll = std::function<void( ToolCall& )>;

    /** One tools/call: its arguments, and the result once the tool finishes.
     *
     * A tool finishes at once, or waits ( Play starting, frames to render, a build )
     * and is polled once a frame on the main thread until it finishes.
     */
    class ToolCall final {
    public:
        ToolCall( std::string tool, nlohmann::json arguments, std::string client );

        auto Poll() -> void;
        auto Wait( ToolPoll poll ) -> void;
        auto Finish( ToolResult result ) -> void;

        MKT_NODISCARD auto GetTool() const -> const std::string& { return mTool; }
        MKT_NODISCARD auto GetClient() const -> const std::string& { return mClient; }
        MKT_NODISCARD auto GetArguments() const -> const nlohmann::json& { return mArguments; }

        /** Reads an argument, or the fallback when it is absent or of another type. */
        template<typename T>
        MKT_NODISCARD auto Get( const std::string_view key, T fallback ) const -> T {
            return GetMember<T>( mArguments, key, std::move( fallback ) );
        }

        MKT_NODISCARD auto Has( std::string_view key ) const -> bool;

        /** An argument, or null when absent. */
        MKT_NODISCARD auto Argument( std::string_view key ) const -> nlohmann::json;

        MKT_NODISCARD auto TakeResult() -> ToolResult;
        MKT_NODISCARD auto IsFinished() const -> bool { return mResult.has_value(); }
        MKT_NODISCARD auto GetElapsed() const -> std::chrono::steady_clock::duration;

    private:
        std::string mTool{};
        nlohmann::json mArguments{};
        std::string mClient{};
        ToolPoll mPoll{};
        eastl::optional<ToolResult> mResult{};
        std::chrono::steady_clock::time_point mStart{ std::chrono::steady_clock::now() };
    };

    using ToolHandler = std::function<void( ToolCall& )>;

    /** Something an assistant can do in the editor. */
    struct Tool {
        // How clients list it.
        std::string mName{};
        std::string mTitle{};
        std::string mDescription{};
        std::string mGroup{};

        // What it may do, takes and runs.
        ToolAccess mAccess{ ToolAccess::eRead };
        nlohmann::json mInputSchema{};
        ToolHandler mHandler{};

        bool mIdempotent{};

        /** Runs arbitrary code: registered only while Preferences allow code execution. */
        bool mRunsCode{};
    };

    /** Something an assistant can read, such as the scripting guide. */
    struct Resource {
        std::string mUri{};
        std::string mName{};
        std::string mTitle{};
        std::string mDescription{};
        std::string mMimeType{ "text/markdown" };
        std::function<eastl::optional<std::string>()> mRead{};
    };

    /** Resources that change while the editor runs ( the project's skills ), listed on each request. */
    using ResourceProvider = std::function<eastl::vector<Resource>()>;

    /** What the agent may see of the catalogue. */
    struct CatalogFilter {
        bool mReadOnly{};
        bool mAllowCode{};
        eastl::vector<std::string> mDisabled{};
    };

    /** Builds a tool's input schema: an object with typed, described properties. */
    class SchemaBuilder final {
    public:
        auto Property( std::string_view name, nlohmann::json schema, bool required = false ) -> SchemaBuilder&;
        auto String( std::string_view name, std::string_view description, bool required = false ) -> SchemaBuilder&;
        auto Number( std::string_view name, std::string_view description, bool required = false ) -> SchemaBuilder&;
        auto Object( std::string_view name, std::string_view description, bool required = false ) -> SchemaBuilder&;
        auto Integer( std::string_view name, std::string_view description, bool required = false ) -> SchemaBuilder&;
        auto Boolean( std::string_view name, std::string_view description, bool required = false ) -> SchemaBuilder&;
        auto Vector3( std::string_view name, std::string_view description, bool required = false ) -> SchemaBuilder&;
        auto Array( std::string_view name, std::string_view description, nlohmann::json items, bool required = false ) -> SchemaBuilder&;
        auto Enum( std::string_view name, std::string_view description, std::initializer_list<std::string_view> values, bool required = false ) -> SchemaBuilder&;

        MKT_NODISCARD auto Build() const -> nlohmann::json;

    private:
        nlohmann::json mProperties{ nlohmann::json::object() };
        nlohmann::json mRequired{ nlohmann::json::array() };
    };

    /** The tools and resources the editor offers to agents, in registration order. */
    class Catalog final {
    public:
        auto Register( Tool tool ) -> void;
        auto Register( Resource resource ) -> void;
        auto Register( ResourceProvider provider ) -> void;

        MKT_NODISCARD auto FindTool( std::string_view name ) const -> const Tool*;
        MKT_NODISCARD auto GetResource( std::string_view uri ) const -> eastl::optional<Resource>;

        MKT_NODISCARD auto GetTools() const -> eastl::span<const Tool> { return mTools; }

        /** The fixed resources, then the providers' current ones. */
        MKT_NODISCARD auto ListResources() const -> eastl::vector<Resource>;

        MKT_NODISCARD static auto IsAvailable( const Tool& tool, const CatalogFilter& filter ) -> bool;

        /** The tool as tools/list describes it. */
        MKT_NODISCARD static auto Describe( const Tool& tool ) -> nlohmann::json;

    private:
        eastl::vector<Tool> mTools{};
        eastl::vector<Resource> mResources{};
        eastl::vector<ResourceProvider> mProviders{};
    };
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_CATALOG_HH
