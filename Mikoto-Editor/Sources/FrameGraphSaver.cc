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

#include <cstring>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include <stb_image_write.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Application/EditorPaths.hh>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

#include <Diagnostics/FrameGraphSaver.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr cstr kTemplate{ "FrameGraph/Page.html" };
    static constexpr std::string_view kReportMark{ "{{report}}" }; /**< Where the page has its data. */
    static constexpr usize kChannels{ 4 };
    static constexpr int kJpegQuality{ 85 };

    // A pass may not run again for a long time: its picture stays empty.
    static constexpr std::chrono::seconds kLongestWait{ 3 };

    // What the page says, by the keys without what they have in common.
    static constexpr eastl::string_view kWordPrefix{ "frame_graph_" };
    static constexpr eastl::array kWords{
        "tab_memory", "tab_problems", "search", "summary", "no_problems", "no_shared_memory", "gpu", "cpu", "requested", "committed", "kept",
        "kind", "kind_draws", "kind_compute", "kind_rays", "kind_copies", "kind_decode", "kind_encode", "kind_generic", "queue", "queue_graphics", "queue_compute",
        "state_idle", "state_unused", "state_disabled", "draws", "dispatches", "ray_dispatches", "barriers", "reads", "writes", "name", "size", "format",
        "memory", "lives", "lives_always", "lives_outside", "shares", "buffer", "show_skipped", "group_passes", "runs", "runs_frame", "runs_wake", "runs_once",
    };

    static auto GetWords() -> nlohmann::json {
        nlohmann::json words = nlohmann::json::object();

        for ( const auto *word: kWords ) {
            words[word] = MKT_LOC( ( eastl::string{ kWordPrefix } + word ).c_str() ).c_str();
        }

        return words;
    }

    /** A JPEG that a page can show without another file. */
    static auto ToDataUrl( const eastl::vector<u8> &pixels, const uint2 &size ) -> std::string {
        eastl::vector<u8> file{};
        const auto append{ []( void *context, void *data, const int count ) {
            auto &bytes{ *static_cast<eastl::vector<u8> *>( context ) };
            const auto *first{ static_cast<const u8 *>( data ) };
            bytes.insert( bytes.end(), first, first + count );
        } };
        stbi_write_jpg_to_func( append, MKT_ADDRESSOF( file ), static_cast<int>( size.x ), static_cast<int>( size.y ), kChannels, pixels.data(), kJpegQuality );
        return "data:image/jpeg;base64," + yaml::EncodeBase64( file.data(), file.size() );
    }

    /** As text inside of a script of a page, which would end at the first closing tag. */
    static auto ToScriptText( const nlohmann::json &json ) -> std::string {
        static constexpr std::string_view kEscaped{ "\\u003c" };
        auto text{ json.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ) };

        for ( auto place{ text.find( '<' ) }; place != std::string::npos; place = text.find( '<', place + kEscaped.size() ) ) {
            text.replace( place, 1, kEscaped );
        }

        return text;
    }

    auto FrameGraphSaver::IsBusy() const -> bool {
        return mPictures || mWriting.valid();
    }

    auto FrameGraphSaver::Start( FrameGraphReport report, const FrameGraph *graph, const filesystem::Path &path ) -> void {
        MKT_BEGIN_PROFILER();

        if ( IsBusy() ) {
            return;
        }

        const filesystem::Path source{ GetEditorPaths().mTemplates / kTemplate };
        const auto file{ source.Exists() ? filesystem::FileService::Get()->ReadFile( source ) : filesystem::FileHandle{} };

        if ( file.IsEmpty() ) {
            MKT_CORE_LOGGER_ERROR( "{} is missing, so the frame graph can't be saved as a page", source.GetC_Str() );
            return;
        }

        mTemplate = file->GetContentsString();
        mReport = eastl::move( report );
        mGraph = graph;
        mPath = path;
        mTiles.clear();
        mFirst = 0;

        for ( const auto &pass: mReport.mGraph.mPasses ) {
            for ( const auto resource: pass.mWrites ) {
                if ( mReport.mGraph.mResources[resource].mType == FGResourceType::eTexture ) {
                    mTiles.push_back( { .mResource = resource } );
                }
            }
        }

        mPictures = eastl::make_unique<FrameGraphPictures>();

        if ( mTiles.empty() || !mPictures->HasSheet() ) {
            Write();
            return;
        }

        BeginRound();
    }

    auto FrameGraphSaver::GetRound() -> eastl::span<Tile> {
        return { mTiles.data() + mFirst, glm::min( mTiles.size() - mFirst, FrameGraphPictures::kSheetPictures ) };
    }

    auto FrameGraphSaver::BeginRound() -> void {
        mPictures->Forget();
        mIsCopying = false;
        mStart = std::chrono::steady_clock::now();
    }

    auto FrameGraphSaver::Update() -> bool {
        if ( mWriting.valid() && mWriting.wait_for( std::chrono::seconds{} ) == std::future_status::ready ) {
            if ( mWriting.get() ) {
                MKT_CORE_LOGGER_INFO( "The frame graph was saved as {}", mPath.GetC_Str() );
            }
            else {
                MKT_CORE_LOGGER_ERROR( "{} could not be written", mPath.GetC_Str() );
            }
        }

        if ( !mPictures ) {
            return false;
        }

        MKT_BEGIN_PROFILER();
        mPictures->Begin( mGraph, true );
        const auto &graph{ mReport.mGraph };
        bool hasAll{ true };

        for ( auto &tile: GetRound() ) {
            const auto &resource{ graph.mResources[tile.mResource] };
            const auto picture{ mPictures->GetSmall( graph.mPasses[resource.mWriter].mName, resource ) };
            tile.mOffset = picture ? picture->mOffset : uint2{};
            tile.mSize = picture ? picture->mSize : uint2{};
            hasAll &= picture.has_value();
        }

        const bool isLate{ std::chrono::steady_clock::now() - mStart > kLongestWait };

        if ( !mIsCopying && ( hasAll || isLate ) ) {
            mPictures->RequestSheet();
            mIsCopying = true;
            mStart = std::chrono::steady_clock::now();
        }
        else if ( mIsCopying ) {
            const auto sheet{ mPictures->TakeSheet() };

            if ( sheet.empty() && !isLate ) {
                return true;
            }

            Cut( sheet );
            mFirst += GetRound().size();

            if ( mFirst < mTiles.size() ) {
                BeginRound();
            }
            else {
                Write();
            }
        }

        return mPictures != nullptr;
    }

    auto FrameGraphSaver::Cut( const eastl::span<const u8> sheet ) -> void {
        if ( sheet.empty() ) {
            return;
        }

        for ( auto &tile: GetRound() ) {
            const usize rowBytes{ tile.mSize.x * kChannels };
            tile.mPixels.resize( rowBytes * tile.mSize.y );

            for ( u32 row{}; row < tile.mSize.y; ++row ) {
                const usize first{ ( usize{ tile.mOffset.y + row } * FrameGraphPictures::kSheetSide + tile.mOffset.x ) * kChannels };
                std::memcpy( tile.mPixels.data() + row * rowBytes, sheet.data() + first, rowBytes );
            }
        }
    }

    auto FrameGraphSaver::Write() -> void {
        mPictures.reset();
        mWriting = std::async( std::launch::async, [report = eastl::move( mReport ), tiles = eastl::move( mTiles ), page = eastl::move( mTemplate ), words = GetWords(), path = mPath]() mutable {
            auto json = DescribeFrameGraph( report );
            json["words"] = std::move( words );
            json["savedAt"] = std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::system_clock::now().time_since_epoch() ).count();

            for ( const auto &tile: tiles ) {
                if ( !tile.mPixels.empty() ) {
                    json["resources"][tile.mResource]["picture"] = ToDataUrl( tile.mPixels, tile.mSize );
                }
            }

            std::string text{ page.data(), page.size() };
            const auto mark{ text.find( kReportMark ) };

            if ( mark == std::string::npos ) {
                return false;
            }

            text.replace( mark, kReportMark.size(), ToScriptText( json ) );
            return filesystem::ReplaceFileContents( path, text.data(), text.size() );
        } );
    }
}// namespace mikoto::editor
