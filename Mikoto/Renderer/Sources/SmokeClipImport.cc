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
#include <cctype>
#include <charconv>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include <EASTL/algorithm.h>

#include <Assets/SmokeClip.hh>

#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Renderer/Clouds/CloudVolumeIO.hh>
#include <Renderer/Smoke/SmokeClipImport.hh>

namespace mikoto::renderer {

    using namespace core;

    static constexpr const char *kPartialExtension{ ".partial" };

    // A file's name before its number, and the number.
    static auto SplitName( const std::string &stem ) -> std::pair<std::string, u64> {
        auto begin{ stem.size() };

        while ( begin > 0 && std::isdigit( static_cast<unsigned char>( stem[begin - 1] ) ) != 0 ) {
            --begin;
        }

        u64 number{ std::numeric_limits<u64>::max() };

        if ( begin < stem.size() ) {
            std::from_chars( stem.data() + begin, stem.data() + stem.size(), number );
        }

        return { stem.substr( 0, begin ), number };
    }

    auto SmokeClipImport::FindFiles( const filesystem::Path &source ) -> eastl::vector<filesystem::Path> {
        const auto path{ source.GetPathTyped<std::filesystem::path>() };
        const auto [name, number]{ SplitName( path.stem().string() ) };

        if ( number == std::numeric_limits<u64>::max() ) {
            return { source };
        }

        std::vector<std::pair<u64, std::filesystem::path>> found{};
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ path.parent_path(), error } ) {
            if ( entry.is_regular_file( error ) && entry.path().extension() == path.extension() ) {
                const auto [otherName, otherNumber]{ SplitName( entry.path().stem().string() ) };

                if ( otherName == name && otherNumber != std::numeric_limits<u64>::max() ) {
                    found.emplace_back( otherNumber, entry.path() );
                }
            }
        }

        std::sort( found.begin(), found.end() );
        eastl::vector<filesystem::Path> files{};

        for ( const auto &[index, file]: found ) {
            files.push_back( filesystem::Path{ file } );
        }

        return files;
    }

    // The first grid with one of these names: the programs that write such files don't agree on them.
    static auto FindGrid( const eastl::vector<eastl::string> &grids, const std::initializer_list<const char *> names ) -> const eastl::string * {
        for ( const auto *name: names ) {
            const auto *found{ eastl::find_if( grids.begin(), grids.end(), [name]( const eastl::string &grid ) { return grid.comparei( name ) == 0; } ) };

            if ( found != grids.end() ) {
                return found;
            }
        }

        return nullptr;
    }

    SmokeClipImport::SmokeClipImport( const SmokeClipImportSettings &settings ) {
        const auto source{ settings.mSource.GetPathTyped<std::filesystem::path>() };
        auto name{ SplitName( source.stem().string() ).first };

        while ( !name.empty() && ( name.back() == '_' || name.back() == '.' || name.back() == '-' ) ) {
            name.pop_back();
        }

        mTarget = filesystem::Path{ source.parent_path() / ( ( name.empty() ? source.parent_path().filename().string() : name ) + asset::SmokeClip::kExtension ) };

        threading::TaskService::Get()->ExecuteWorkerTask( [progress = mProgress, settings, target = mTarget]() {
            try {
                Run( settings, target, *progress );
                progress->mState = State::eDone;
            } catch ( const std::exception &error ) {
                progress->mError = error.what();
                progress->mState = State::eFailed;
                MKT_CORE_LOGGER_ERROR( "'{}' was not imported: {}", settings.mSource.GetC_Str(), error.what() );
            }
        } );
    }

    SmokeClipImport::~SmokeClipImport() {
        mProgress->mIsCancelled = true;
    }

    auto SmokeClipImport::Run( const SmokeClipImportSettings &settings, const filesystem::Path &target, Progress &progress ) -> void {
        const auto files{ FindFiles( settings.mSource ) };

        if ( files.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "There is no .vdb file." );
        }

        const auto names{ CloudVolumeIO::ListVdbGrids( files.front() ) };
        const auto *density{ FindGrid( names, { "density", "smoke", "density_scale" } ) };
        const auto *heat{ FindGrid( names, { "flames", "flame", "fire", "burn", "temperature", "heat" } ) };

        if ( !density ) {
            MKT_THROW_RUNTIME_ERROR( "The files have no channel named density." );
        }

        eastl::vector<eastl::string> grids{ *density };

        if ( heat ) {
            grids.push_back( *heat );
        }

        // First how large everything gets, then the frames.
        const auto finish{ [&progress, count = static_cast<f32>( 2 * files.size() )]( const usize done ) {
            progress.mDone = static_cast<f32>( done ) / count;

            if ( progress.mIsCancelled ) {
                MKT_THROW_RUNTIME_ERROR( "It was stopped." );
            }
        } };

        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };
        f32 finest{ std::numeric_limits<f32>::max() };
        eastl::vector<f32> peaks( grids.size(), 0.0f );

        for ( usize index{}; index < files.size(); ++index ) {
            const auto extent{ CloudVolumeIO::GetVdbExtent( files[index], grids ) };

            if ( !extent.mIsEmpty ) {
                minimum = glm::min( minimum, extent.mMinimum );
                maximum = glm::max( maximum, extent.mMaximum );
                finest = glm::min( finest, extent.mVoxelSize );
            }

            for ( usize channel{}; channel < peaks.size(); ++channel ) {
                peaks[channel] = glm::max( peaks[channel], extent.mPeaks[channel] );
            }

            finish( index + 1 );
        }

        if ( glm::any( glm::greaterThanEqual( minimum, maximum ) ) || peaks.front() <= 0.0f ) {
            MKT_THROW_RUNTIME_ERROR( "There is no smoke in the files." );
        }

        // Sides of the clip's box along the axes of the files: with z up, y runs into the picture.
        const auto extent{ maximum - minimum };
        const auto side{ settings.mIsZUp ? float3{ extent.x, extent.z, extent.y } : extent };
        const auto mostVoxels{ glm::clamp( settings.mMaxSide, asset::kSmokeBrickSide, asset::kMaxSmokeSide ) };
        const auto voxel{ glm::max( finest, glm::max( side.x, glm::max( side.y, side.z ) ) / static_cast<f32>( mostVoxels ) ) };
        const auto bricks{ glm::clamp( uint3{ glm::ceil( side / ( voxel * static_cast<f32>( asset::kSmokeBrickSide ) ) - 1e-3f ) }, uint3{ 1 },
            uint3{ asset::kMaxSmokeSide / asset::kSmokeBrickSide } ) };

        VdbSampling sampling{
            .mStepX = { voxel, 0.0f, 0.0f },
            .mStepY = settings.mIsZUp ? float3{ 0.0f, 0.0f, voxel } : float3{ 0.0f, voxel, 0.0f },
            .mStepZ = settings.mIsZUp ? float3{ 0.0f, -voxel, 0.0f } : float3{ 0.0f, 0.0f, voxel },
            .mSize = bricks * asset::kSmokeBrickSide,
        };

        // The box is a little larger than the smoke, which stays in its middle and stands on its floor.
        const float3 spare{ 0.5f * ( static_cast<f32>( sampling.mSize.x ) * voxel - side.x ), 0.0f, 0.5f * ( static_cast<f32>( sampling.mSize.z ) * voxel - side.z ) };
        const auto corner{ settings.mIsZUp ? float3{ minimum.x - spare.x, maximum.y + spare.z, minimum.z } : minimum - spare };
        sampling.mOrigin = corner + 0.5f * ( sampling.mStepX + sampling.mStepY + sampling.mStepZ );

        const auto partial{ filesystem::Path{ target.GetPathTyped<std::filesystem::path>().string() + kPartialExtension } };
        asset::SmokeClipWriter writer{ partial, bricks, static_cast<u32>( files.size() ), voxel * settings.mScale, settings.mFramesPerSecond };

        for ( usize index{}; index < files.size(); ++index ) {
            auto values{ CloudVolumeIO::SampleVdb( files[index], grids, sampling ) };

            for ( usize channel{}; channel < values.size(); ++channel ) {
                const auto scale{ peaks[channel] > 0.0f ? 1.0f / peaks[channel] : 0.0f };

                for ( auto &value: values[channel] ) {
                    value *= scale;
                }
            }

            writer.AddFrame( values.front(), values.size() > 1 ? eastl::span<const f32>{ values.back() } : eastl::span<const f32>{} );
            finish( files.size() + index + 1 );
        }

        writer.Finish();
        std::filesystem::rename( partial.GetPathTyped<std::filesystem::path>(), target.GetPathTyped<std::filesystem::path>() );
    }

    auto SmokeClipImport::GetState() const -> State {
        return mProgress->mState;
    }

    auto SmokeClipImport::GetProgress() const -> f32 {
        return mProgress->mDone;
    }

    auto SmokeClipImport::GetError() const -> const eastl::string & {
        return mProgress->mError;
    }

    auto SmokeClipImport::GetTarget() const -> const filesystem::Path & {
        return mTarget;
    }
}// namespace mikoto::renderer
