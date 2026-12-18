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


#include <EASTL/algorithm.h>

#include <Mcp/McpCatalog.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i32 kJsonIndent{ 2 };
    static constexpr core::usize kVectorComponents{ 3 };

    auto ToolResult::Text( const std::string_view text ) -> ToolResult {
        ToolResult result{};
        result.AddText( text );
        return result;
    }

    auto ToolResult::Error( const std::string_view text ) -> ToolResult {
        ToolResult result{ Text( text ) };
        result.mIsError = true;
        return result;
    }

    auto ToolResult::Json( nlohmann::json value ) -> ToolResult {
        ToolResult result{ Text( value.dump( kJsonIndent ) ) };

        // structuredContent must be an object for older clients: wrap anything else.
        result.mStructured = value.is_object() ? std::move( value ) : nlohmann::json{ { "value", std::move( value ) } };
        return result;
    }

    auto ToolResult::AddText( const std::string_view text ) -> ToolResult& {
        mContent.push_back( { { "type", "text" }, { "text", text } } );
        return *this;
    }

    auto ToolResult::AddImage( std::string base64, const std::string_view mimeType ) -> ToolResult& {
        mContent.push_back( { { "type", "image" }, { "data", std::move( base64 ) }, { "mimeType", mimeType } } );
        return *this;
    }

    auto ToolResult::ToJson() const -> nlohmann::json {
        nlohmann::json json{ { "content", mContent }, { "isError", mIsError } };

        if ( !mStructured.is_null() ) {
            json["structuredContent"] = mStructured;
        }

        return json;
    }

    ToolCall::ToolCall( std::string tool, nlohmann::json arguments, std::string client )
        : mTool{ std::move( tool ) }, mArguments( std::move( arguments ) ), mClient{ std::move( client ) } {
        if ( !mArguments.is_object() ) {
            mArguments = nlohmann::json::object();
        }
    }

    auto ToolCall::Has( const std::string_view key ) const -> bool {
        const auto member{ mArguments.find( key ) };
        return member != mArguments.end() && !member->is_null();
    }

    auto ToolCall::Argument( const std::string_view key ) const -> nlohmann::json {
        return GetMember<nlohmann::json>( mArguments, key, nullptr );
    }

    auto ToolCall::Finish( ToolResult result ) -> void {
        mResult = std::move( result );
        mPoll = {};
    }

    auto ToolCall::Wait( ToolPoll poll ) -> void {
        mPoll = std::move( poll );
    }

    auto ToolCall::Poll() -> void {
        if ( IsFinished() ) {
            return;
        }

        if ( !mPoll ) {
            Finish( ToolResult::Error( "The tool returned without a result." ) );
            return;
        }

        // Taken out while it runs: it may finish the call or wait on another poll. Its own state persists.
        auto poll{ std::move( mPoll ) };
        poll( *this );

        if ( !IsFinished() && !mPoll ) {
            mPoll = std::move( poll );
        }
    }

    auto ToolCall::GetElapsed() const -> std::chrono::steady_clock::duration {
        return std::chrono::steady_clock::now() - mStart;
    }

    auto ToolCall::TakeResult() -> ToolResult {
        auto result{ std::move( *mResult ) };
        mResult.reset();
        return result;
    }

    auto SchemaBuilder::Property( const std::string_view name, nlohmann::json schema, const bool required ) -> SchemaBuilder& {
        mProperties[std::string{ name }] = std::move( schema );

        if ( required ) {
            mRequired.push_back( name );
        }

        return *this;
    }

    auto SchemaBuilder::String( const std::string_view name, const std::string_view description, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "string" }, { "description", description } }, required );
    }

    auto SchemaBuilder::Integer( const std::string_view name, const std::string_view description, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "integer" }, { "description", description } }, required );
    }

    auto SchemaBuilder::Number( const std::string_view name, const std::string_view description, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "number" }, { "description", description } }, required );
    }

    auto SchemaBuilder::Boolean( const std::string_view name, const std::string_view description, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "boolean" }, { "description", description } }, required );
    }

    auto SchemaBuilder::Enum( const std::string_view name, const std::string_view description, const std::initializer_list<std::string_view> values, const bool required ) -> SchemaBuilder& {
        nlohmann::json options = nlohmann::json::array();

        for ( const auto value: values ) {
            options.push_back( value );
        }

        return Property( name, { { "type", "string" }, { "description", description }, { "enum", std::move( options ) } }, required );
    }

    auto SchemaBuilder::Vector3( const std::string_view name, const std::string_view description, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "array" }, { "description", description }, { "items", { { "type", "number" } } }, { "minItems", kVectorComponents }, { "maxItems", kVectorComponents } }, required );
    }

    auto SchemaBuilder::Array( const std::string_view name, const std::string_view description, nlohmann::json items, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "array" }, { "description", description }, { "items", std::move( items ) } }, required );
    }

    auto SchemaBuilder::Object( const std::string_view name, const std::string_view description, const bool required ) -> SchemaBuilder& {
        return Property( name, { { "type", "object" }, { "description", description } }, required );
    }

    auto SchemaBuilder::Build() const -> nlohmann::json {
        nlohmann::json schema{ { "type", "object" }, { "properties", mProperties } };

        if ( !mRequired.empty() ) {
            schema["required"] = mRequired;
        }

        return schema;
    }

    auto Catalog::Register( Tool tool ) -> void {
        if ( tool.mInputSchema.is_null() ) {
            tool.mInputSchema = SchemaBuilder{}.Build();
        }

        mTools.push_back( std::move( tool ) );
    }

    auto Catalog::Register( Resource resource ) -> void {
        mResources.push_back( std::move( resource ) );
    }

    auto Catalog::Register( ResourceProvider provider ) -> void {
        mProviders.push_back( std::move( provider ) );
    }

    auto Catalog::ListResources() const -> eastl::vector<Resource> {
        eastl::vector<Resource> resources{ mResources };

        for ( const auto& provider: mProviders ) {
            for ( auto& resource: provider() ) {
                resources.push_back( std::move( resource ) );
            }
        }

        return resources;
    }

    auto Catalog::FindTool( const std::string_view name ) const -> const Tool* {
        const auto tool{ eastl::find_if( mTools.begin(), mTools.end(), [name]( const Tool& entry ) { return entry.mName == name; } ) };
        return tool == mTools.end() ? nullptr : tool;
    }

    auto Catalog::GetResource( const std::string_view uri ) const -> eastl::optional<Resource> {
        for ( auto& resource: ListResources() ) {
            if ( resource.mUri == uri ) {
                return std::move( resource );
            }
        }

        return eastl::nullopt;
    }

    auto Catalog::IsAvailable( const Tool& tool, const CatalogFilter& filter ) -> bool {
        if ( filter.mReadOnly && tool.mAccess != ToolAccess::eRead ) {
            return false;
        }

        if ( tool.mRunsCode && !filter.mAllowCode ) {
            return false;
        }

        return eastl::find( filter.mDisabled.begin(), filter.mDisabled.end(), tool.mName ) == filter.mDisabled.end();
    }

    auto Catalog::Describe( const Tool& tool ) -> nlohmann::json {
        const bool readOnly{ tool.mAccess == ToolAccess::eRead };
        return nlohmann::json{
            { "name", tool.mName },
            { "title", tool.mTitle },
            { "description", tool.mDescription },
            { "inputSchema", tool.mInputSchema },
            { "annotations", {
                                 { "title", tool.mTitle },
                                 { "readOnlyHint", readOnly },
                                 { "destructiveHint", tool.mAccess == ToolAccess::eExecute },
                                 { "idempotentHint", readOnly || tool.mIdempotent },
                                 { "openWorldHint", false },
                             } },
        };
    }
}// namespace mikoto::editor::mcp
