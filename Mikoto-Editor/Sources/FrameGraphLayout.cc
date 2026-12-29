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
#include <EASTL/numeric.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Diagnostics/FrameGraphLayout.hh>

#include <Math/Math.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u32 kNone{ FGSnapshotResource::kNone };

    auto FrameGraphLayout::FindBox( const u32 pass ) const -> const FrameGraphBox * {
        const auto found{ eastl::find_if( mBoxes.begin(), mBoxes.end(), [&]( const FrameGraphBox &box ) {
            return eastl::find( box.mPasses.begin(), box.mPasses.end(), pass ) != box.mPasses.end();
        } ) };
        return found == mBoxes.end() ? nullptr : &*found;
    }

    auto FrameGraphLayout::GetRow( const FrameGraphBox &box, const u32 resource ) -> f32 {
        const auto found{ eastl::find( box.mResources.begin(), box.mResources.end(), resource ) };
        const auto row{ static_cast<f32>( found - box.mResources.begin() ) + 0.5f };
        return found == box.mResources.end() ? kHeadHeight * 0.5f : kHeadHeight + box.mPictureHeight + row * kRowHeight;
    }

    auto FindSources( const FrameGraphSnapshot &graph, const u32 pass ) -> eastl::vector<bool> {
        eastl::vector<bool> isNeeded( graph.mPasses.size() );
        eastl::vector<u32> open{ pass };

        const auto visit{ [&]( const u32 resource ) {
            if ( resource != kNone && graph.mResources[resource].mWriter != kNone && !isNeeded[graph.mResources[resource].mWriter] ) {
                open.push_back( graph.mResources[resource].mWriter );
            }
        } };

        while ( !open.empty() ) {
            const auto index{ open.back() };
            open.pop_back();

            if ( eastl::exchange( isNeeded[index], true ) ) {
                continue;
            }

            for ( const auto read: graph.mPasses[index].mReads ) {
                visit( read );
            }

            // It may add to what was there already.
            for ( const auto written: graph.mPasses[index].mWrites ) {
                visit( graph.mResources[written].mPrevious );
            }
        }

        return isNeeded;
    }

    /** Puts the passes into boxes, and finds the lines between them. */
    static auto MakeBoxes( const FrameGraphSnapshot &graph, const FrameGraphView &view ) -> FrameGraphLayout {
        static constexpr usize kMostRows{ 5 };

        FrameGraphLayout layout{};
        eastl::vector<u32> boxOf( graph.mPasses.size(), kNone );
        ankerl::unordered_dense::map<eastl::string, u32> groups{};
        const auto isNeeded{ view.mOnlyFor ? FindSources( graph, *view.mOnlyFor ) : eastl::vector<bool>( graph.mPasses.size(), true ) };

        for ( u32 index{}; index < graph.mPasses.size(); ++index ) {
            const auto &pass{ graph.mPasses[index] };

            if ( !isNeeded[index] || ( !view.mShowsSkipped && pass.mState != FGPassState::eRan ) ) {
                continue;
            }

            const bool isGroup{ !pass.mGroup.empty() && !view.mOpenGroups.contains( pass.mGroup ) };

            if ( const auto group{ groups.find( pass.mGroup ) }; isGroup && group != groups.end() ) {
                boxOf[index] = group->second;
                layout.mBoxes[group->second].mPasses.push_back( index );
                continue;
            }

            boxOf[index] = static_cast<u32>( layout.mBoxes.size() );
            layout.mBoxes.push_back( {
                .mName = isGroup ? pass.mGroup : pass.mName,
                .mIsGroup = isGroup,
                .mPasses = { index },
            } );

            if ( isGroup ) {
                groups.emplace( pass.mGroup, boxOf[index] );
            }
        }

        const auto isShown{ [&]( const FGSnapshotResource &resource ) {
            return resource.mType == FGResourceType::eTexture || ( view.mShowsBuffers && resource.mType != FGResourceType::eInvalid );
        } };

        // What was read before anything wrote it this frame came from whoever wrote it last.
        ankerl::unordered_dense::map<FGResourceHandle, u32> lastWriter{};

        for ( const auto &resource: graph.mResources ) {
            if ( resource.mWriter != kNone ) {
                lastWriter[resource.mHandle] = resource.mWriter;
            }
        }

        const auto connect{ [&]( const u32 writer, const u32 reader, const u32 resource, const bool isFromLastFrame ) {
            if ( writer == kNone || reader == kNone || boxOf[writer] == kNone || boxOf[reader] == kNone || boxOf[writer] == boxOf[reader] ) {
                return;
            }

            const FrameGraphLine line{ .mFrom = boxOf[writer], .mTo = boxOf[reader], .mResource = resource, .mIsFromLastFrame = isFromLastFrame };
            const bool isKnown{ eastl::any_of( layout.mLines.rbegin(), layout.mLines.rend(), [&]( const FrameGraphLine &other ) {
                return other.mFrom == line.mFrom && other.mTo == line.mTo && other.mResource == line.mResource;
            } ) };

            if ( !isKnown ) {
                layout.mLines.push_back( line );
            }
        } };

        for ( u32 index{}; index < graph.mResources.size(); ++index ) {
            const auto &resource{ graph.mResources[index] };

            if ( !isShown( resource ) ) {
                continue;
            }

            const auto last{ lastWriter.find( resource.mHandle ) };
            const bool isFromLastFrame{ resource.mWriter == kNone && last != lastWriter.end() };

            for ( const auto reader: resource.mReaders ) {
                connect( isFromLastFrame ? last->second : resource.mWriter, reader, index, isFromLastFrame );
            }

            if ( resource.mPrevious != kNone ) {
                connect( graph.mResources[resource.mPrevious].mWriter, resource.mWriter, resource.mPrevious, false );
            }
        }

        // The rows of a box: what leaves it, and everything for a single pass.
        for ( u32 boxIndex{}; boxIndex < layout.mBoxes.size(); ++boxIndex ) {
            auto &box{ layout.mBoxes[boxIndex] };

            for ( const auto pass: box.mPasses ) {
                for ( const auto written: graph.mPasses[pass].mWrites ) {
                    const auto &resource{ graph.mResources[written] };
                    const bool leaves{ resource.mIsOutput || eastl::any_of( resource.mReaders.begin(), resource.mReaders.end(), [&]( const u32 reader ) { return boxOf[reader] != boxIndex; } ) };

                    if ( isShown( resource ) && ( leaves || !box.mIsGroup ) ) {
                        box.mResources.push_back( written );
                    }
                }
            }

            eastl::stable_sort( box.mResources.begin(), box.mResources.end(), [&]( const u32 left, const u32 right ) {
                return graph.mResources[left].mBytes > graph.mResources[right].mBytes;
            } );

            if ( box.mResources.size() > kMostRows ) {
                box.mLeftOut = static_cast<u32>( box.mResources.size() - kMostRows );
                box.mResources.resize( kMostRows );
            }

            const auto rows{ static_cast<f32>( box.mResources.size() + ( box.mLeftOut > 0 ? 1 : 0 ) ) };
            const bool hasImage{ eastl::any_of( box.mResources.begin(), box.mResources.end(), [&]( const u32 index ) { return graph.mResources[index].mType == FGResourceType::eTexture; } ) };
            box.mPictureHeight = view.mShowsPictures && hasImage ? FrameGraphLayout::kPictureHeight : 0.0f;
            box.mSize = {
                FrameGraphLayout::kBoxWidth,
                FrameGraphLayout::kHeadHeight + box.mPictureHeight + rows * FrameGraphLayout::kRowHeight + FrameGraphLayout::kBoxPadding,
            };
        }

        return layout;
    }

    /** The column of each box. Boxes are in the order of their first passes, so a line back is one to an earlier box. */
    static auto PlaceInLayers( FrameGraphLayout &layout ) -> u32 {
        u32 count{ layout.mBoxes.empty() ? 0u : 1u };
        eastl::vector<eastl::vector<u32>> readers( layout.mBoxes.size() );
        eastl::vector<bool> hasSource( layout.mBoxes.size() );

        for ( const auto &line: layout.mLines ) {
            if ( line.mFrom < line.mTo && !line.mIsFromLastFrame ) {
                readers[line.mFrom].push_back( line.mTo );
                hasSource[line.mTo] = true;
            }
        }

        for ( u32 index{}; index < layout.mBoxes.size(); ++index ) {
            for ( const auto reader: readers[index] ) {
                layout.mBoxes[reader].mLayer = glm::max( layout.mBoxes[reader].mLayer, layout.mBoxes[index].mLayer + 1 );
                count = glm::max( count, layout.mBoxes[reader].mLayer + 1 );
            }
        }

        // What reads nothing stands right before its first reader rather than at the far left.
        for ( u32 index{}; index < layout.mBoxes.size(); ++index ) {
            if ( hasSource[index] || readers[index].empty() ) {
                continue;
            }

            u32 nearest{ count };

            for ( const auto reader: readers[index] ) {
                nearest = glm::min( nearest, layout.mBoxes[reader].mLayer );
            }

            layout.mBoxes[index].mLayer = nearest - 1;
        }

        return count;
    }

    /** Moves the boxes of each column up and down until they stand near the ones they are connected to. */
    static auto PlaceInColumns( FrameGraphLayout &layout, const u32 layerCount ) -> void {
        static constexpr f32 kColumnGap{ 4.0f };
        static constexpr f32 kRowGap{ 1.3f };
        static constexpr u32 kSweeps{ 8 };

        eastl::vector<eastl::vector<u32>> columns( layerCount );
        eastl::vector<eastl::vector<u32>> neighbors( layout.mBoxes.size() );

        for ( u32 index{}; index < layout.mBoxes.size(); ++index ) {
            columns[layout.mBoxes[index].mLayer].push_back( index );
        }

        for ( const auto &line: layout.mLines ) {
            if ( !line.mIsFromLastFrame ) {
                neighbors[line.mFrom].push_back( line.mTo );
                neighbors[line.mTo].push_back( line.mFrom );
            }
        }

        const auto getMiddle{ [&]( const u32 box ) { return layout.mBoxes[box].mPosition.y + layout.mBoxes[box].mSize.y * 0.5f; } };

        // One below the other, around the middle.
        const auto stack{ [&]( const eastl::vector<u32> &column, const f32 middle ) {
            f32 height{ -kRowGap };

            for ( const auto box: column ) {
                height += layout.mBoxes[box].mSize.y + kRowGap;
            }

            f32 top{ middle - height * 0.5f };

            for ( const auto box: column ) {
                layout.mBoxes[box].mPosition.y = top;
                top += layout.mBoxes[box].mSize.y + kRowGap;
            }
        } };

        for ( const auto &column: columns ) {
            stack( column, 0.0f );
        }

        for ( u32 sweep{}; sweep < kSweeps; ++sweep ) {
            for ( u32 step{}; step < layerCount; ++step ) {
                auto &column{ columns[sweep % 2 == 0 ? step : layerCount - 1 - step] };
                eastl::vector<eastl::pair<f32, u32>> wanted{};
                f32 average{};

                for ( const auto box: column ) {
                    f32 sum{};

                    for ( const auto neighbor: neighbors[box] ) {
                        sum += getMiddle( neighbor );
                    }

                    const f32 middle{ neighbors[box].empty() ? getMiddle( box ) : sum / static_cast<f32>( neighbors[box].size() ) };
                    wanted.emplace_back( middle, box );
                    average += middle / static_cast<f32>( column.size() );
                }

                eastl::stable_sort( wanted.begin(), wanted.end(), []( const auto &left, const auto &right ) { return left.first < right.first; } );
                eastl::transform( wanted.begin(), wanted.end(), column.begin(), []( const auto &entry ) { return entry.second; } );
                stack( column, average );
            }
        }

        f32 top{ layout.mBoxes.empty() ? 0.0f : layout.mBoxes.front().mPosition.y };

        for ( const auto &box: layout.mBoxes ) {
            top = glm::min( top, box.mPosition.y );
        }

        for ( auto &box: layout.mBoxes ) {
            box.mPosition.x = static_cast<f32>( box.mLayer ) * ( FrameGraphLayout::kBoxWidth + kColumnGap );
            box.mPosition.y -= top;
        }
    }

    auto GetBoxKey( const FrameGraphBox &box ) -> eastl::string {
        return box.mIsGroup ? "group/" + box.mName : box.mName;
    }

    auto LayOutFrameGraph( const FrameGraphSnapshot &graph, const FrameGraphView &view ) -> FrameGraphLayout {
        MKT_BEGIN_PROFILER();
        auto layout{ MakeBoxes( graph, view ) };
        PlaceInColumns( layout, PlaceInLayers( layout ) );
        return layout;
    }

    auto ToDot( const FrameGraphSnapshot &graph ) -> eastl::string {
        eastl::string text{ "digraph FrameGraph {\n    rankdir=LR;\n    node [shape=box];\n" };

        for ( u32 index{}; index < graph.mPasses.size(); ++index ) {
            const auto &pass{ graph.mPasses[index] };
            text += string::Format( "    p{} [label=\"{}\"{}];\n", index, pass.mName, pass.mState == FGPassState::eRan ? "" : ", style=dashed" );
        }

        for ( const auto &resource: graph.mResources ) {
            for ( const auto reader: resource.mReaders ) {
                if ( resource.mWriter != kNone && resource.mWriter != reader ) {
                    text += string::Format( "    p{} -> p{} [label=\"{}\"];\n", resource.mWriter, reader, resource.mName );
                }
            }
        }

        text += "}\n";
        return text;
    }
}// namespace mikoto::editor
