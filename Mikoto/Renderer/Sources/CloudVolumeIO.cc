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
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <memory>
#include <regex>
#include <vector>

#include <stb_image.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Clouds/CloudVolumeIO.hh>

#if MIKOTO_ENABLE_OPENVDB
#include <openvdb/io/File.h>
#include <openvdb/openvdb.h>
#include <openvdb/tools/Interpolation.h>
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#endif

namespace mikoto::renderer {

    using namespace core;

#if MIKOTO_ENABLE_OPENVDB
    // Timberdoodle's loader establishes a common dense domain and loads independent
    // slices with worker-local accessors. Keep that structure, but retain Mikoto's
    // Y-up axes, bounded CloudVoxel output and independently transformed float/double grids.
    // https://github.com/Sunset-Flock/Timberdoodle/blob/4543041a010dcdf18543bc9ed13ef1b175b47872/src/scene/openvdb_loader.cpp
    struct CloudVdbChannel {
        openvdb::FloatGrid::Ptr mFloat{};
        openvdb::DoubleGrid::Ptr mDouble{};

        MKT_NODISCARD auto GetGrid() const -> const openvdb::GridBase&;
        MKT_NODISCARD auto HasGrid() const -> bool;
    };

    // Accessors cache sparse-tree nodes and must not be shared by sampling workers.
    // Affine world-to-index steps are computed once per channel/worker instead of
    // repeating a matrix transform for every voxel. Box sampling retains background
    // values, inactive tiles and interpolation at each channel's own resolution.
    struct CloudVdbSampler {
        std::unique_ptr<openvdb::FloatGrid::ConstAccessor> mFloat{};
        std::unique_ptr<openvdb::DoubleGrid::ConstAccessor> mDouble{};
        openvdb::Vec3d mOrigin{};
        openvdb::Vec3d mStepX{};
        openvdb::Vec3d mStepY{};
        openvdb::Vec3d mStepZ{};

        CloudVdbSampler( const CloudVdbChannel& channel,
            const openvdb::Vec3d& worldOrigin, const openvdb::Vec3d& worldStep );
        CloudVdbSampler( const CloudVdbChannel& channel, const VdbSampling& sampling );

        MKT_NODISCARD auto GetValue( uint3 coordinate, f32 fallback ) const -> f32;
    };

    auto CloudVdbChannel::GetGrid() const -> const openvdb::GridBase& {
        return mFloat ? static_cast<const openvdb::GridBase&>( *mFloat ) : *mDouble;
    }

    auto CloudVdbChannel::HasGrid() const -> bool {
        return mFloat || mDouble;
    }

    CloudVdbSampler::CloudVdbSampler( const CloudVdbChannel& channel,
        const openvdb::Vec3d& worldOrigin, const openvdb::Vec3d& worldStep ) {
        if ( !channel.HasGrid() ) {
            return;
        }

        const auto& transform{ channel.GetGrid().transform() };
        mOrigin = transform.worldToIndex( worldOrigin );
        mStepX = transform.worldToIndex( worldOrigin + openvdb::Vec3d{ worldStep.x(), 0, 0 } ) - mOrigin;
        mStepY = transform.worldToIndex( worldOrigin + openvdb::Vec3d{ 0, worldStep.y(), 0 } ) - mOrigin;
        mStepZ = transform.worldToIndex( worldOrigin + openvdb::Vec3d{ 0, 0, worldStep.z() } ) - mOrigin;

        if ( channel.mFloat ) {
            mFloat = std::make_unique<openvdb::FloatGrid::ConstAccessor>( channel.mFloat->tree() );
        } else {
            mDouble = std::make_unique<openvdb::DoubleGrid::ConstAccessor>( channel.mDouble->tree() );
        }
    }

    static auto ToVdb( const float3& value ) -> openvdb::Vec3d {
        return { value.x, value.y, value.z };
    }

    CloudVdbSampler::CloudVdbSampler( const CloudVdbChannel& channel, const VdbSampling& sampling )
        : CloudVdbSampler{ channel, ToVdb( sampling.mOrigin ), openvdb::Vec3d{ 0.0 } } {
        const auto& transform{ channel.GetGrid().transform() };
        mStepX = transform.worldToIndex( ToVdb( sampling.mOrigin + sampling.mStepX ) ) - mOrigin;
        mStepY = transform.worldToIndex( ToVdb( sampling.mOrigin + sampling.mStepY ) ) - mOrigin;
        mStepZ = transform.worldToIndex( ToVdb( sampling.mOrigin + sampling.mStepZ ) ) - mOrigin;
    }

    auto CloudVdbSampler::GetValue( uint3 coordinate, f32 fallback ) const -> f32 {
        const auto index{ mOrigin + mStepX * coordinate.x + mStepY * coordinate.y + mStepZ * coordinate.z };

        if ( mFloat ) {
            return openvdb::tools::BoxSampler::sample( *mFloat, index );
        }
        if ( mDouble ) {
            return static_cast<f32>( openvdb::tools::BoxSampler::sample( *mDouble, index ) );
        }

        return fallback;
    }

    static auto ReadVdbChannel( openvdb::io::File& file, const eastl::string& requested,
        std::initializer_list<const char*> aliases, bool required ) -> CloudVdbChannel {
        eastl::string selected{ requested };

        if ( selected.empty() ) {
            for ( const auto* alias: aliases ) {
                if ( file.hasGrid( alias ) ) {
                    selected = alias;
                    break;
                }
            }
        }

        if ( selected.empty() ) {
            if ( required ) {
                MKT_THROW_RUNTIME_ERROR( "VDB has no recognized cloud density/profile channel; select its grid name explicitly." );
            }

            return {};
        }
        if ( !file.hasGrid( selected.c_str() ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "VDB file has no grid named '{}'.", selected ).c_str() );
        }

        const auto grid{ file.readGrid( selected.c_str() ) };
        CloudVdbChannel channel{};

        if ( grid->isType<openvdb::FloatGrid>() ) {
            channel.mFloat = openvdb::gridPtrCast<openvdb::FloatGrid>( grid );
        } else if ( grid->isType<openvdb::DoubleGrid>() ) {
            channel.mDouble = openvdb::gridPtrCast<openvdb::DoubleGrid>( grid );
        } else {
            MKT_THROW_RUNTIME_ERROR( "Cloud VDB channels must be scalar float or double grids." );
        }

        if ( grid->getGridClass() == openvdb::GRID_LEVEL_SET || !grid->transform().isLinear() ) {
            MKT_THROW_RUNTIME_ERROR( "Cloud import expects fog/profile values with an affine transform, not a level set or frustum grid." );
        }

        return channel;
    }

    static auto GetVdbDomain( std::initializer_list<const CloudVdbChannel*> channels ) -> openvdb::BBoxd {
        constexpr u32 kBoxCornerCount{ 8 };
        constexpr u32 kAxisCount{ 3 };
        openvdb::BBoxd domain{};

        for ( const auto* channel: channels ) {
            if ( !channel->HasGrid() ) {
                continue;
            }

            const auto& grid{ channel->GetGrid() };
            const auto active{ grid.evalActiveVoxelBoundingBox() };

            if ( active.empty() ) {
                continue;
            }

            // An active coordinate denotes a voxel centre. Include its half-voxel
            // support and transform all corners: min/max alone fail for rotation or
            // reflection. Union every selected channel so disjoint bounds are not cropped.
            for ( u32 corner{}; corner < kBoxCornerCount; ++corner ) {
                openvdb::Vec3d index{};

                for ( u32 axis{}; axis < kAxisCount; ++axis ) {
                    index[axis] = ( corner & ( 1u << axis ) ) ? double( active.max()[axis] ) + 0.5 :
                        double( active.min()[axis] ) - 0.5;
                }

                domain.expand( grid.transform().indexToWorld( index ) );
            }
        }

        if ( domain.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "The selected VDB cloud channels have no active voxel domain." );
        }

        return domain;
    }
#endif

    auto CloudVolumeIO::ListVdbGrids( const filesystem::Path &path ) -> eastl::vector<eastl::string> {
#if MIKOTO_ENABLE_OPENVDB
        openvdb::initialize();
        openvdb::io::File file{ path.GetC_Str() };
        file.open();
        eastl::vector<eastl::string> names{};
        for ( auto it{ file.beginName() }; it != file.endName(); ++it ) {
            names.emplace_back( it.gridName().c_str() );
        }
        file.close();
        return names;
#else
        MKT_THROW_RUNTIME_ERROR( "Native VDB import requires MIKOTO_ENABLE_OPENVDB at configuration time." );
#endif
    }

    auto CloudVolumeIO::ImportVdb( const filesystem::Path &path, const CloudVolumeImportSettings &settings ) -> CloudImportedVolume {
#if MIKOTO_ENABLE_OPENVDB
        constexpr u32 kMaximumImportResolution{ 256 };
        constexpr u32 kSamplingSliceGrain{ 1 };

        // This is an external-file allocation boundary: reject an invalid budget
        // before multiplying dimensions or entering the distance-profile baker.
        if ( settings.mMaxResolution == 0 || settings.mMaxResolution > kMaximumImportResolution ) {
            MKT_THROW_INVALID_ARGUMENT( "VDB import resolution must be between 1 and 256 voxels per axis." );
        }

        openvdb::initialize();
        openvdb::io::File file{ path.GetC_Str() };
        // Load selected trees before closing the file or starting parallel sampling.
        // No worker retains a mapping to a source file that the user may replace.
        file.open( false );
        const auto profile{ ReadVdbChannel( file, settings.mProfileGrid, { "dimensional_profile", "profile" }, false ) };
        const auto density{ ReadVdbChannel( file, settings.mDensityGrid, { "density_scale", "density", "densityScale" }, !profile.HasGrid() ) };
        const auto detail{ ReadVdbChannel( file, settings.mDetailGrid, { "detail_type", "detail", "detailType" }, false ) };
        file.close();

        const auto domain{ GetVdbDomain( { &profile, &density, &detail } ) };
        const auto span{ domain.extents() };
        const double longest{ std::max( { span.x(), span.y(), span.z() } ) };
        CloudImportedVolume result{};
        uint3 dimensions{};

        for ( u32 axis{}; axis < 3; ++axis ) {
            dimensions[axis] = glm::clamp( static_cast<u32>( std::ceil( settings.mMaxResolution * span[axis] / longest ) ),
                1u, settings.mMaxResolution );
            result.mWorldMinimum[axis] = static_cast<f32>( domain.min()[axis] );
            result.mWorldMaximum[axis] = static_cast<f32>( domain.max()[axis] );
        }

        const openvdb::Vec3d worldStep{ span.x() / dimensions.x, span.y() / dimensions.y, span.z() / dimensions.z };
        const auto worldOrigin{ domain.min() + worldStep * 0.5 };
        const usize count{ usize( dimensions.x ) * dimensions.y * dimensions.z };
        result.mGrid.mDimensions = dimensions;
        result.mGrid.mVoxels.resize( count );
        eastl::vector<f32> scalar{};

        if ( !profile.HasGrid() ) {
            scalar.resize( count );
        }

        // Each Z slice owns a disjoint output range and peak value. The reduction
        // after the join avoids both shared accessor caches and racy peak updates.
        std::vector<f32> slicePeaks( dimensions.z, 1.0f );
        tbb::parallel_for( tbb::blocked_range<u32>{ 0, dimensions.z, kSamplingSliceGrain },
            [&]( const tbb::blocked_range<u32>& slices ) {
                const CloudVdbSampler profileSampler{ profile, worldOrigin, worldStep };
                const CloudVdbSampler densitySampler{ density, worldOrigin, worldStep };
                const CloudVdbSampler detailSampler{ detail, worldOrigin, worldStep };

                for ( u32 z{ slices.begin() }; z < slices.end(); ++z ) {
                    f32 peak{ 1.0f };

                    for ( u32 y{}; y < dimensions.y; ++y ) {
                        for ( u32 x{}; x < dimensions.x; ++x ) {
                            const uint3 coordinate{ x, y, z };
                            const usize index{ x + usize( dimensions.x ) * ( y + usize( dimensions.y ) * z ) };
                            const f32 sampledDensity{ glm::max( densitySampler.GetValue( coordinate, 1.0f ), 0.0f ) };
                            result.mGrid.mVoxels[index] = {
                                .mProfile = glm::clamp( profileSampler.GetValue( coordinate, 1.0f ), 0.0f, 1.0f ),
                                .mDetailType = glm::clamp( detailSampler.GetValue( coordinate, settings.mDetailType ), 0.0f, 1.0f ),
                                .mDensityScale = sampledDensity,
                            };

                            if ( !scalar.empty() ) {
                                scalar[index] = sampledDensity;
                            }

                            peak = glm::max( peak, sampledDensity );
                        }
                    }

                    slicePeaks[z] = peak;
                }
            } );

        const f32 peak{ *std::max_element( slicePeaks.begin(), slicePeaks.end() ) };
        result.mDensityMultiplier = peak;

        if ( profile.HasGrid() ) {
            for ( auto& voxel: result.mGrid.mVoxels ) {
                voxel.mDensityScale /= peak;
            }
        } else {
            for ( auto& value: scalar ) {
                value /= peak;
            }

            // A scalar fog grid needs Mikoto's distance-derived envelope. Keep the
            // detail field already sampled above; a second sparse-tree pass would
            // duplicate the expensive work and could lose independent transforms.
            auto voxels{ CloudDensityBaker::BuildVolume( dimensions, scalar, settings.mDetailType,
                settings.mProfileDepth, result.mWorldMaximum - result.mWorldMinimum ) };

            if ( detail.HasGrid() ) {
                for ( usize index{}; index < count; ++index ) {
                    voxels[index].mDetailType = result.mGrid.mVoxels[index].mDetailType;
                }
            }

            result.mGrid.mVoxels = eastl::move( voxels );
        }

        return result;
#else
        MKT_THROW_RUNTIME_ERROR( "Native VDB import requires MIKOTO_ENABLE_OPENVDB at configuration time." );
#endif
    }

#if MIKOTO_ENABLE_OPENVDB
    static auto ReadVdbChannels( const filesystem::Path &path, const eastl::vector<eastl::string> &grids ) -> eastl::vector<CloudVdbChannel> {
        openvdb::initialize();
        openvdb::io::File file{ path.GetC_Str() };
        file.open( false );
        eastl::vector<CloudVdbChannel> channels{};

        for ( const auto &grid: grids ) {
            channels.push_back( ReadVdbChannel( file, grid, {}, true ) );
        }

        file.close();
        return channels;
    }
#endif

    auto CloudVolumeIO::GetVdbExtent( const filesystem::Path &path, const eastl::vector<eastl::string> &grids ) -> VdbExtent {
#if MIKOTO_ENABLE_OPENVDB
        VdbExtent extent{};
        extent.mVoxelSize = std::numeric_limits<f32>::max();

        for ( const auto &channel: ReadVdbChannels( path, grids ) ) {
            f32 peak{};
            const auto measure{ [&peak]( const auto &grid ) {
                for ( auto value{ grid.cbeginValueOn() }; value; ++value ) {
                    peak = std::max( peak, static_cast<f32>( *value ) );
                }
            } };

            if ( channel.mFloat ) {
                measure( *channel.mFloat );
            }
            else {
                measure( *channel.mDouble );
            }

            extent.mPeaks.push_back( peak );

            if ( channel.GetGrid().activeVoxelCount() == 0 ) {
                continue;
            }

            const auto domain{ GetVdbDomain( { &channel } ) };
            const auto size{ channel.GetGrid().voxelSize() };
            const float3 minimum{ domain.min().x(), domain.min().y(), domain.min().z() };
            const float3 maximum{ domain.max().x(), domain.max().y(), domain.max().z() };
            extent.mMinimum = extent.mIsEmpty ? minimum : glm::min( extent.mMinimum, minimum );
            extent.mMaximum = extent.mIsEmpty ? maximum : glm::max( extent.mMaximum, maximum );
            extent.mVoxelSize = std::min( extent.mVoxelSize, static_cast<f32>( std::min( { size.x(), size.y(), size.z() } ) ) );
            extent.mIsEmpty = false;
        }

        return extent;
#else
        MKT_THROW_RUNTIME_ERROR( "Native VDB import requires MIKOTO_ENABLE_OPENVDB at configuration time." );
#endif
    }

    auto CloudVolumeIO::SampleVdb( const filesystem::Path &path, const eastl::vector<eastl::string> &grids, const VdbSampling &sampling ) -> eastl::vector<eastl::vector<f32>> {
#if MIKOTO_ENABLE_OPENVDB
        const auto &size{ sampling.mSize };
        eastl::vector<eastl::vector<f32>> values{};

        for ( const auto &channel: ReadVdbChannels( path, grids ) ) {
            auto &target{ values.push_back() };
            target.resize( usize{ size.x } * size.y * size.z );

            tbb::parallel_for( tbb::blocked_range<u32>{ 0, size.z }, [&]( const tbb::blocked_range<u32> &slices ) {
                const CloudVdbSampler sampler{ channel, sampling };

                for ( u32 z{ slices.begin() }; z < slices.end(); ++z ) {
                    for ( u32 y{}; y < size.y; ++y ) {
                        for ( u32 x{}; x < size.x; ++x ) {
                            target[x + usize{ size.x } * ( y + usize{ size.y } * z )] = std::max( sampler.GetValue( { x, y, z }, 0.0f ), 0.0f );
                        }
                    }
                }
            } );
        }

        return values;
#else
        MKT_THROW_RUNTIME_ERROR( "Native VDB import requires MIKOTO_ENABLE_OPENVDB at configuration time." );
#endif
    }

    auto CloudVolumeIO::ImportSlices( const filesystem::Path &path, const CloudVolumeImportSettings &settings ) -> CloudImportedVolume {
        const auto source{ path.GetPathTyped<std::filesystem::path>() };
        const auto stem{ source.stem().string() };
        const std::regex numbering{ R"(^(.*?)([0-9]+)([^0-9]*)$)" };
        std::smatch first{};
        if ( !std::regex_match( stem, first, numbering ) ) {
            MKT_THROW_RUNTIME_ERROR( "Choose a numbered TGA slice, such as cloud_000.tga." );
        }
        struct Slice {
            u32 mIndex{};
            std::filesystem::path mPath{};
        };
        std::vector<Slice> slices{};
        for ( const auto &entry: std::filesystem::directory_iterator{ source.parent_path() } ) {
            if ( !entry.is_regular_file() ) {
                continue;
            }
            auto extension{ entry.path().extension().string() };
            std::transform( extension.begin(), extension.end(), extension.begin(), []( unsigned char c ) {
                return static_cast<char>( std::tolower( c ) );
            } );
            if ( extension != ".tga" ) {
                continue;
            }
            const auto name{ entry.path().stem().string() };
            std::smatch match{};
            if ( std::regex_match( name, match, numbering ) && match[1] == first[1] && match[3] == first[3] ) {
                const auto index{ std::stoull( match[2].str() ) };
                if ( index > UINT32_MAX ) {
                    MKT_THROW_RUNTIME_ERROR( "TGA slice index exceeds the supported range." );
                }
                slices.push_back( { static_cast<u32>( index ), entry.path() } );
            }
        }
        if ( slices.empty() || slices.size() > settings.mMaxResolution ) {
            MKT_THROW_RUNTIME_ERROR( "TGA stack must contain 1..256 slices within the import resolution limit." );
        }
        std::sort( slices.begin(), slices.end(), []( const auto &a, const auto &b ) {
            return a.mIndex < b.mIndex;
        } );
        CloudImportedVolume result{};
        stbi_set_flip_vertically_on_load_thread( 0 );
        for ( usize z{}; z < slices.size(); ++z ) {
            if ( z && slices[z].mIndex != slices[z - 1].mIndex + 1 ) {
                MKT_THROW_RUNTIME_ERROR( "TGA cloud stack contains duplicate indices or missing slices." );
            }
            int width{};
            int height{};
            int channels{};
            std::unique_ptr<stbi_uc, decltype( &stbi_image_free )> pixels{ stbi_load( slices[z].mPath.string().c_str(), &width, &height, &channels, 4 ), stbi_image_free };
            if ( !pixels || width < 1 || height < 1 || width > as<i32>( settings.mMaxResolution ) || height > as<i32>( settings.mMaxResolution ) || channels < 3 ) {
                MKT_THROW_RUNTIME_ERROR( "TGA cloud slices require RGB/RGBA data and dimensions within the import limit." );
            }
            if ( settings.mSliceLayout == CloudSliceLayout::eDistanceProfileTypeDensity && channels != 4 ) {
                MKT_THROW_RUNTIME_ERROR( "Distance/profile/type/density slices require four channels." );
            }
            if ( z == 0 ) {
                result.mGrid.mDimensions = { width, height, slices.size() };
                result.mGrid.mVoxels.resize( usize( width ) * height * slices.size() );
            }
            else if ( result.mGrid.mDimensions.x != width || result.mGrid.mDimensions.y != height ) {
                MKT_THROW_RUNTIME_ERROR( "TGA cloud slices have inconsistent dimensions." );
            }
            for ( usize i{}; i < usize( width ) * height; ++i ) {
                const usize firstChannel{ i * 4 + ( settings.mSliceLayout == CloudSliceLayout::eDistanceProfileTypeDensity ? 1 : 0 ) };
                result.mGrid.mVoxels[i + z * width * height] = { pixels.get()[firstChannel] / 255.0f, pixels.get()[firstChannel + 1] / 255.0f, pixels.get()[firstChannel + 2] / 255.0f };
            }
        }
        result.mWorldMaximum = float3{ result.mGrid.mDimensions };
        return result;
    }

    auto CloudVolumeIO::ExportVdb( const filesystem::Path &path, const CloudImportedVolume &volume ) -> void {
#if MIKOTO_ENABLE_OPENVDB
        const auto size{ volume.mGrid.mDimensions };
        const float3 span{ volume.mWorldMaximum - volume.mWorldMinimum };
        openvdb::initialize();
        openvdb::GridPtrVec grids{};
        const char *names[]{ "dimensional_profile", "detail_type", "density_scale" };
        for ( u32 channel{}; channel < 3; ++channel ) {
            auto grid{ openvdb::FloatGrid::create( 0 ) };
            grid->setName( names[channel] );
            grid->setGridClass( openvdb::GRID_FOG_VOLUME );
            auto transform{ openvdb::math::Transform::createLinearTransform( 1.0 ) };
            transform->postScale( openvdb::Vec3d{ span.x / size.x, span.y / size.y, span.z / size.z } );
            transform->postTranslate( openvdb::Vec3d{ volume.mWorldMinimum.x + span.x / size.x * .5,
                volume.mWorldMinimum.y + span.y / size.y * .5, volume.mWorldMinimum.z + span.z / size.z * .5 } );
            grid->setTransform( transform );
            auto accessor{ grid->getAccessor() };
            for ( u32 z{}; z < size.z; ++z ) {
                for ( u32 y{}; y < size.y; ++y ) {
                    for ( u32 x{}; x < size.x; ++x ) {
                        const auto &voxel{ volume.mGrid.mVoxels[x + usize( size.x ) * ( y + usize( size.y ) * z )] };
                        const f32 value{ channel == 0 ? voxel.mProfile : channel == 1 ? voxel.mDetailType
                                                                                      : voxel.mDensityScale * volume.mDensityMultiplier };
                        // Keep a shared active domain even where profile/type/density are zero.
                        accessor.setValue( openvdb::Coord{ as<i32>( x ), as<i32>( y ), as<i32>( z ) }, value );
                    }
                }
            }
            grids.push_back( grid );
        }
        openvdb::io::File file{ path.GetC_Str() };
        file.write( grids );
        file.close();
#else
        MKT_THROW_RUNTIME_ERROR( "Native VDB export requires MIKOTO_ENABLE_OPENVDB at configuration time." );
#endif
    }

}// namespace mikoto::renderer
