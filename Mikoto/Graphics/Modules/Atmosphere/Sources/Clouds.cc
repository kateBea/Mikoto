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
#include <type_traits>
#include <vector>

#include <stb_image.h>

#include <glm/gtc/quaternion.hpp>

#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Modules/Atmosphere/Clouds.hh>
#include <Graphics/Modules/Atmosphere/CloudsModule.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Landscape/TerrainModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Math/ConvexHull.hh>

#if MIKOTO_ENABLE_OPENVDB
#include <openvdb/io/File.h>
#include <openvdb/openvdb.h>
#include <openvdb/tools/Interpolation.h>
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#endif

// Jolt before anything that includes it indirectly.

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // Files
    // =================================================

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

    // =================================================
    // Density
    // =================================================

    auto CloudDensityBaker::CreateCumulusSkyRecipe() -> CloudAuthoringDescription {
        CloudAuthoringDescription recipe{};
        recipe.mDimensions = { 256, 64, 256 };
        recipe.mDomainAspect = { 13.0f, 1.8f, 13.0f };
        recipe.mProfileDepth = .035f;
        // Three simulated sources are reused over an irregular, broken layout.
        // Dense bases and tall lobes come from the fluid snapshot, not coverage noise.
        for ( core::u32 z{}; z < 4; ++z ) {
            for ( core::u32 x{}; x < 4; ++x ) {
                const core::u32 i{ x + z * 4 };
                CloudAuthoringLayer layer{};
                layer.mFluid.mResolution = 64;
                layer.mFluid.mSteps = 64;
                layer.mFluid.mSeed = 17 + ( i % 3 ) * 74;
                layer.mFluid.mBuoyancy = 1.1f;
                layer.mFluid.mVorticity = 2.1f;
                layer.mFluid.mHumidity = .85f;
                layer.mFluid.mCooling = 1.2f;
                layer.mFluid.mWindShear = .6f;
                layer.mFluid.mDetailType = .82f;
                layer.mFluid.mCloudForm = CloudForm::eCumulus;
                layer.mOffset = { ( core::f32( x ) - 1.5f ) * .23f + ( z == 1 ? .04f : -.02f ),
                    -.04f + core::f32( i % 3 ) * .04f, ( core::f32( z ) - 1.5f ) * .23f + ( x == 1 ? -.04f : .02f ) };
                layer.mScale = { .24f + core::f32( i % 3 ) * .025f, .9f, .27f };
                layer.mRotation.y = core::f32( i * 47 );
                layer.mErosion = .12f;
                recipe.mLayers.push_back( layer );
            }
        }
        return recipe;
    }

    auto CloudDensityBaker::Compose( const CloudAuthoringDescription &description,
        const eastl::vector<CloudLayerGrid> &grids ) -> CloudDensityBake {
        using namespace core;
        const uint3 size{ description.mDimensions == uint3{} ? uint3{ description.mResolution } : description.mDimensions };
        const usize count{ usize( size.x ) * size.y * size.z };
        eastl::vector<f32> density( count, 0 ), detail( count, .75f );
        eastl::vector<CloudDensityBakeDescription> cachedDescriptions{};
        eastl::vector<CloudLayerGrid> cachedFluids{};
        for ( usize layerIndex{}; layerIndex < description.mLayers.size(); ++layerIndex ) {
            const auto &layer{ description.mLayers[layerIndex] };
            if ( !layer.mEnabled ) {
                continue;
            }
            const CloudLayerGrid *source{ &grids[layerIndex] };
            if ( layer.mSource == CloudLayerSource::eFluid ) {
                usize found{};
                while ( found < cachedDescriptions.size() && !( cachedDescriptions[found] == layer.mFluid ) ) {
                    ++found;
                }
                if ( found == cachedDescriptions.size() ) {
                    auto baked{ Bake( layer.mFluid ) };
                    cachedDescriptions.push_back( layer.mFluid );
                    cachedFluids.push_back( { baked.mDimensions, eastl::move( baked.mVoxels ) } );
                }
                source = &cachedFluids[found];
            }
            const bool grid{ layer.mSource == CloudLayerSource::eFluid || layer.mSource == CloudLayerSource::eGrid ||
                             layer.mSource == CloudLayerSource::eMesh || layer.mSource == CloudLayerSource::ePointCloud };
            if ( grid ) {
                for ( const auto &voxel: source->mVoxels ) {
                }
            }
            const auto inverseRotation{ glm::mat3_cast( glm::conjugate( glm::quat{ glm::radians( layer.mRotation ) } ) ) };
            for ( u32 z{}; z < size.z; ++z ) {
                for ( u32 y{}; y < size.y; ++y ) {
                    for ( u32 x{}; x < size.x; ++x ) {
                        const usize i{ x + usize( size.x ) * ( y + usize( size.y ) * z ) };
                        const auto uv{ inverseRotation * ( ( float3{ x, y, z } + .5f ) / float3{ size } - .5f - layer.mOffset ) / layer.mScale + .5f };
                        f32 value{};
                        f32 type{ layer.mFluid.mDetailType };
                        if ( glm::all( glm::greaterThanEqual( uv, float3{ 0 } ) ) && glm::all( glm::lessThanEqual( uv, float3{ 1 } ) ) ) {
                            if ( grid ) {
                                const float3 p{ glm::clamp( uv * float3{ source->mDimensions } - .5f, float3{}, float3{ source->mDimensions - 1u } ) };
                                const uint3 lo{ p };
                                const uint3 hi{ glm::min( lo + 1u, source->mDimensions - 1u ) };
                                const float3 f{ glm::fract( p ) };
                                float3 sample{};
                                for ( u32 dz{}; dz < 2; ++dz ) {
                                    for ( u32 dy{}; dy < 2; ++dy ) {
                                        for ( u32 dx{}; dx < 2; ++dx ) {
                                            const uint3 q{ dx ? hi.x : lo.x, dy ? hi.y : lo.y, dz ? hi.z : lo.z };
                                            const auto &v{ source->mVoxels[q.x + usize( source->mDimensions.x ) * ( q.y + usize( source->mDimensions.y ) * q.z )] };
                                            const float3 w{ glm::mix( 1.0f - f, f, float3{ dx, dy, dz } ) };
                                            sample += float3{ v.mProfile, v.mDetailType, v.mDensityScale } * w.x * w.y * w.z;
                                        }
                                    }
                                }
                                value = sample.x * sample.z;
                                type = sample.y;
                            }
                            else {
                                const float3 p{ glm::abs( uv - .5f ) * 2.0f };
                                const f32 distance{ layer.mSource == CloudLayerSource::eEllipsoid ? glm::length( p ) : glm::max( p.x, glm::max( p.y, p.z ) ) };
                                value = 1 - glm::smoothstep( 1.0f - layer.mSoftness, 1.0f, distance );
                            }
                        }
                        value = glm::clamp( ( value - layer.mErosion ) / glm::max( 1.0f - layer.mErosion, .001f ), 0.0f, 1.0f ) * layer.mOpacity;
                        switch ( layer.mOperation ) {
                            case CloudLayerOperation::eUnion:
                                if ( value > density[i] ) {
                                    detail[i] = type;
                                }
                                density[i] = glm::max( density[i], value );
                                break;
                            case CloudLayerOperation::eSubtract:
                                density[i] *= 1 - value;
                                break;
                            case CloudLayerOperation::eIntersect:
                                density[i] = glm::min( density[i], value );
                                break;
                            case CloudLayerOperation::eReplace:
                                density[i] = value;
                                detail[i] = type;
                                break;
                        }
                    }
                }
            }
        }
        auto voxels{ BuildVolume( size, density, .75f, description.mProfileDepth, description.mDomainAspect ) };
        for ( usize i{}; i < count; ++i ) {
            if ( voxels[i].mDensityScale > 0 ) {
                voxels[i].mDetailType = glm::clamp( detail[i], 0.0f, 1.0f );
            }
        }
        return { uint3{ size }, eastl::move( density ), CloudForm::eCumulus, eastl::move( voxels ) };
    }

    auto CloudDensityBaker::Voxelize( const eastl::vector<core::float3> &positions,
        const eastl::vector<core::u32> &indices, core::uint3 dimensions, core::f32 pointRadius,
        core::f32 detailType, core::f32 profileDepth ) -> CloudLayerGrid {
        using namespace core;
        const u64 count{ u64( dimensions.x ) * dimensions.y * dimensions.z };
        float3 lower{ std::numeric_limits<f32>::max() };
        float3 upper{ -std::numeric_limits<f32>::max() };
        for ( const auto &p: positions ) {
            lower = glm::min( lower, p );
            upper = glm::max( upper, p );
        }
        const auto extent{ upper - lower };
        const f32 scale{ glm::max( glm::max( extent.x, glm::max( extent.y, extent.z ) ), .001f ) };
        const auto center{ lower + extent * .5f };
        eastl::vector<float3> vertices{};
        vertices.reserve( positions.size() );
        for ( const auto &point: positions ) {
            vertices.push_back( ( point - center ) / scale * .9f + .5f );
        }
        eastl::vector<f32> density( static_cast<usize>( count ), 0 );
        const auto index{ [dimensions]( uint3 p ) {
            return usize( p.x ) + usize( dimensions.x ) * ( p.y + usize( dimensions.y ) * p.z );
        } };

        if ( indices.empty() ) {
            // Sparse point splats only visit their affected voxel bounds.
            for ( const auto &point: vertices ) {
                const uint3 lo{ glm::clamp( glm::floor( ( point - pointRadius ) * float3{ dimensions } ), float3{}, float3{ dimensions - 1u } ) };
                const uint3 hi{ glm::clamp( glm::ceil( ( point + pointRadius ) * float3{ dimensions } ), float3{}, float3{ dimensions - 1u } ) };
                for ( u32 z{ lo.z }; z <= hi.z; ++z ) {
                    for ( u32 y{ lo.y }; y <= hi.y; ++y ) {
                        for ( u32 x{ lo.x }; x <= hi.x; ++x ) {
                            const uint3 p{ x, y, z };
                            const f32 distance{ glm::length( ( float3{ p } + .5f ) / float3{ dimensions } - point ) };
                            density[index( p )] = glm::max( density[index( p )], 1 - glm::smoothstep( pointRadius * .6f, pointRadius, distance ) );
                        }
                    }
                }
            }
        }
        else {
            struct Triangle {
                float3 mA{};
                float3 mB{};
                float3 mC{};
                float3 mCenter{};
            };
            struct Node {
                float3 mLower{};
                float3 mUpper{};
                u32 mBegin{};
                u32 mCount{};
                u32 mLeft{};
                u32 mRight{};
            };
            eastl::vector<Triangle> triangles{};
            triangles.reserve( indices.size() / 3 );
            for ( usize i{}; i < indices.size(); i += 3 ) {
                const auto a{ vertices[indices[i]] };
                const auto b{ vertices[indices[i + 1]] };
                const auto c{ vertices[indices[i + 2]] };
                triangles.push_back( Triangle{
                    .mA = a,
                    .mB = b,
                    .mC = c,
                    .mCenter = ( a + b + c ) / 3.0f,
                } );
            }
            eastl::vector<Node> nodes{};
            const auto build{ [&]( auto &&self, u32 begin, u32 length ) -> u32 {
                const u32 id{ static_cast<u32>( nodes.size() ) };
                Node node{
                    .mLower = float3{ 1e30f },
                    .mUpper = float3{ -1e30f },
                    .mBegin = begin,
                    .mCount = length,
                };
                for ( u32 i{ begin }; i < begin + length; ++i ) {
                    const auto &t{ triangles[i] };
                    node.mLower = glm::min( node.mLower, glm::min( t.mA, glm::min( t.mB, t.mC ) ) );
                    node.mUpper = glm::max( node.mUpper, glm::max( t.mA, glm::max( t.mB, t.mC ) ) );
                }
                nodes.push_back( node );
                if ( length > 8 ) {
                    const auto extent{ node.mUpper - node.mLower };
                    const u32 axis{ extent.x > extent.y ? ( extent.x > extent.z ? 0u : 2u ) : ( extent.y > extent.z ? 1u : 2u ) };
                    const u32 middle{ begin + length / 2 };
                    std::nth_element( triangles.begin() + begin, triangles.begin() + middle, triangles.begin() + begin + length,
                        [axis]( const Triangle &a, const Triangle &b ) {
                            return a.mCenter[axis] < b.mCenter[axis];
                        } );
                    nodes[id].mLeft = self( self, begin, middle - begin );
                    nodes[id].mRight = self( self, middle, begin + length - middle );
                    nodes[id].mCount = 0;
                }
                return id;
            } };
            build( build, 0, static_cast<u32>( triangles.size() ) );
            const float3 direction{ glm::normalize( float3{ 1.0f, .000371f, .000719f } ) };
            const auto inverse{ 1.0f / direction };
            for ( u32 z{}; z < dimensions.z; ++z ) {
                for ( u32 y{}; y < dimensions.y; ++y ) {
                    for ( u32 x{}; x < dimensions.x; ++x ) {
                        const uint3 p{ x, y, z };
                        const float3 origin{ ( float3{ p } + .5f ) / float3{ dimensions } };
                        u32 stack[64]{};
                        u32 top{ 1 };
                        u32 hits{};
                        while ( top > 0 ) {
                            const auto &node{ nodes[stack[--top]] };
                            const auto a{ ( node.mLower - origin ) * inverse };
                            const auto b{ ( node.mUpper - origin ) * inverse };
                            const auto lo{ glm::min( a, b ) };
                            const auto hi{ glm::max( a, b ) };
                            if ( glm::min( hi.x, glm::min( hi.y, hi.z ) ) < glm::max( 0.0f, glm::max( lo.x, glm::max( lo.y, lo.z ) ) ) ) {
                                continue;
                            }
                            if ( node.mCount == 0 ) {
                                stack[top++] = node.mLeft;
                                stack[top++] = node.mRight;
                                continue;
                            }
                            for ( u32 i{ node.mBegin }; i < node.mBegin + node.mCount; ++i ) {
                                const auto &t{ triangles[i] };
                                const auto e1{ t.mB - t.mA };
                                const auto e2{ t.mC - t.mA };
                                const auto h{ glm::cross( direction, e2 ) };
                                const f32 determinant{ glm::dot( e1, h ) };
                                if ( glm::abs( determinant ) < 1e-10f ) {
                                    continue;
                                }
                                const auto v{ origin - t.mA };
                                const auto q{ glm::cross( v, e1 ) };
                                const f32 u{ glm::dot( v, h ) / determinant };
                                const f32 w{ glm::dot( direction, q ) / determinant };
                                hits += u >= 0 && w >= 0 && u + w <= 1 && glm::dot( e2, q ) / determinant > 1e-7f;
                            }
                        }
                        density[index( p )] = ( hits & 1u ) ? 1.0f : 0.0f;
                    }
                }
            }
        }
        return { dimensions, BuildVolume( dimensions, density, detailType, profileDepth ) };
    }

    auto CloudDensityBaker::BuildVolume( core::uint3 dimensions, const eastl::vector<core::f32> &density,
        core::f32 detailType, core::f32 profileDepth, core::float3 aspect ) -> eastl::vector<CloudVoxel> {
        using namespace core;

        const u64 count{ u64( dimensions.x ) * dimensions.y * dimensions.z };

        aspect /= glm::min( aspect.x, glm::min( aspect.y, aspect.z ) );

        // Exact separable squared Euclidean distance to empty cells. The lower
        // envelope of parabolas keeps each line linear in its voxel count.
        constexpr f32 infinity{ 1e20f };
        eastl::vector<f32> distance( density.size() );
        for ( usize i{}; i < density.size(); ++i ) {
            distance[i] = density[i] > 0 ? infinity : 0;
        }

        const auto index{ [dimensions]( uint3 p ) -> usize {
            return usize( p.x ) + usize( dimensions.x ) * ( usize( p.y ) + usize( dimensions.y ) * p.z );
        } };
        for ( u32 axis{}; axis < 3; ++axis ) {
            const u32 length{ dimensions[axis] };
            const f32 spacing{ aspect[axis] / length };
            const f32 squaredSpacing{ spacing * spacing };
            for ( u64 line{}; line < count / length; ++line ) {
                uint3 p{ axis == 0 ? uint3{ 0, line % dimensions.y, line / dimensions.y } : axis == 1 ? uint3{ line % dimensions.x, 0, line / dimensions.x }
                                                                                                      : uint3{ line % dimensions.x, line / dimensions.x, 0 } };
                f32 values[256]{};
                f32 boundaries[257]{};
                i32 features[256]{};
                i32 last{ -1 };
                for ( u32 sample{}; sample < length; ++sample ) {
                    p[axis] = sample;
                    values[sample] = distance[index( p )];
                    if ( values[sample] >= infinity ) {
                        continue;
                    }
                    f32 crossing{ -infinity };
                    while ( last >= 0 ) {
                        const i32 previous{ features[last] };
                        crossing = ( values[sample] - values[previous] + squaredSpacing * ( f32( sample ) * sample - f32( previous ) * previous ) ) /
                                   ( 2 * squaredSpacing * ( f32( sample ) - previous ) );
                        if ( crossing > boundaries[last] ) {
                            break;
                        }
                        --last;
                    }
                    features[++last] = as<i32>( sample );
                    boundaries[last] = last == 0 ? -infinity : crossing;
                    boundaries[last + 1] = infinity;
                }
                i32 selected{};
                for ( u32 sample{}; sample < length; ++sample ) {
                    p[axis] = sample;
                    while ( selected < last && boundaries[selected + 1] < sample ) {
                        ++selected;
                    }
                    const f32 delta{ last < 0 ? 0 : f32( sample ) - features[selected] };
                    distance[index( p )] = last < 0 ? infinity : values[features[selected]] + delta * delta * squaredSpacing;
                }
            }
        }

        eastl::vector<CloudVoxel> voxels( density.size() );
        const float3 spacing{ aspect / float3{ dimensions } };
        const f32 halfVoxel{ .5f * glm::min( spacing.x, glm::min( spacing.y, spacing.z ) ) };
        for ( u32 z{}; z < dimensions.z; ++z ) {
            for ( u32 y{}; y < dimensions.y; ++y ) {
                for ( u32 x{}; x < dimensions.x; ++x ) {
                    const uint3 p{ x, y, z };
                    const auto i{ index( p ) };
                    if ( density[i] <= 0 ) {
                        continue;
                    }
                    const float3 uv{ ( float3{ p } + .5f ) / float3{ dimensions } };
                    const float3 edge{ glm::min( uv, 1.0f - uv ) * aspect };
                    const f32 inside{ glm::min( glm::max( std::sqrt( distance[i] ) - halfVoxel, 0.0f ),
                        glm::min( edge.x, glm::min( edge.y, edge.z ) ) ) };
                    voxels[i] = { glm::clamp( inside / profileDepth, 0.0f, 1.0f ),
                        glm::clamp( detailType + ( uv.y - .5f ) * .2f, 0.0f, 1.0f ),
                        glm::clamp( density[i], 0.0f, 1.0f ) };
                }
            }
        }
        return voxels;
    }

    auto CloudDensityBaker::Bake( const CloudDensityBakeDescription &description ) -> CloudDensityBake {
        using namespace core;


        const i32 size{ as<i32>( description.mResolution ) };
        const usize count{ usize( size ) * size * size };
        const auto index{ [size]( i32 x, i32 y, i32 z ) -> usize {
            return usize( x ) + usize( size ) * ( usize( y ) + usize( size ) * z );
        } };
        const auto interiorIndex{ [&]( i32 x, i32 y, i32 z ) {
            return index( glm::clamp( x, 1, size - 2 ), glm::clamp( y, 1, size - 2 ), glm::clamp( z, 1, size - 2 ) );
        } };
        const auto cells{ [&]( auto &&action ) {
            for ( i32 z{ 1 }; z < size - 1; ++z ) {
                for ( i32 y{ 1 }; y < size - 1; ++y ) {
                    for ( i32 x{ 1 }; x < size - 1; ++x ) {
                        action( x, y, z, index( x, y, z ) );
                    }
                }
            }
        } };
        const auto sample{ [&]( const auto &values, float3 position ) {
            position = glm::clamp( position, float3{ 0 }, float3{ size - 1.001f } );
            const auto lo{ glm::ivec3{ glm::floor( position ) } };
            const auto f{ glm::fract( position ) };
            typename std::decay_t<decltype( values )>::value_type result{};

            for ( i32 z{}; z < 2; ++z ) {
                for ( i32 y{}; y < 2; ++y ) {
                    for ( i32 x{}; x < 2; ++x ) {
                        const auto weight{ glm::mix( 1.0f - f, f, float3{ x, y, z } ) };
                        result += values[index( lo.x + x, lo.y + y, lo.z + z )] * weight.x * weight.y * weight.z;
                    }
                }
            }
            return result;
        } };

        eastl::vector<f32> density( count, 0 ), nextDensity( count, 0 ), source( count, 0 );
        eastl::vector<f32> pressure( count, 0 ), nextPressure( count, 0 ), divergence( count, 0 ), curlMagnitude( count, 0 );
        eastl::vector<float3> velocity( count, float3{ 0 } ), nextVelocity( count, float3{ 0 } ), curl( count, float3{ 0 } );
        u32 random{ description.mSeed };
        const auto unitRandom{ [&]() -> f32 {
            random = random * 1664525u + 1013904223u;
            return as<f32>( random >> 8 ) / 16777216.0f;
        } };

        // Regional banks start spread across the domain; cumulus retains the
        // compact updraft. Both go through the same offline fluid solver.
        const bool bank{ description.mCloudForm != CloudForm::eCumulus };
        for ( u32 puff{}; puff < ( bank ? 14u : 6u ); ++puff ) {
            const float3 centre{ ( ( bank ? .16f : .32f ) + unitRandom() * ( bank ? .68f : .36f ) ) * size,
                ( .24f + unitRandom() * .14f ) * size,
                ( ( bank ? .16f : .32f ) + unitRandom() * ( bank ? .68f : .36f ) ) * size };
            const f32 radius{ ( .13f + unitRandom() * .07f ) * size };
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                const f32 distance{ glm::length( float3{ x, y, z } - centre ) };
                source[i] = glm::max( source[i], 1 - glm::smoothstep( radius * .55f, radius, distance ) );
            } );
        }
        density = source;
        eastl::vector<f32> temperature{ source };
        eastl::vector<f32> vapor{ source };
        for ( auto &moisture: vapor ) {
            moisture *= description.mHumidity;
        }
        eastl::vector<f32> nextTemperature( count ), nextVapor( count ), reverseDensity( count );

        // Semi-Lagrangian transport and a pressure projection follow the
        // stable-fluids workflow; this is Mikoto's small authoring solver.
        // https://www.dgp.toronto.edu/public_user/stam/reality/Research/pdf/GDC03.pdf
        // 
        // Nubis uses offline fluids to author cloud shapes, rather than running
        // a complete fluid simulation in every rendered frame.
        // https://www.guerrilla-games.com/read/nubis-cubed
        constexpr f32 dt{ .08f };
        for ( u32 step{}; step < description.mSteps; ++step ) {
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                nextVelocity[i] = sample( velocity, float3{ x, y, z } - velocity[i] * dt );
            } );
            velocity.swap( nextVelocity );
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                const auto dx{ ( velocity[index( x + 1, y, z )] - velocity[index( x - 1, y, z )] ) * .5f };
                const auto dy{ ( velocity[index( x, y + 1, z )] - velocity[index( x, y - 1, z )] ) * .5f };
                const auto dz{ ( velocity[index( x, y, z + 1 )] - velocity[index( x, y, z - 1 )] ) * .5f };
                curl[i] = { dy.z - dz.y, dz.x - dx.z, dx.y - dy.x };
                curlMagnitude[i] = glm::length( curl[i] );
            } );
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                const float3 gradient{ curlMagnitude[index( x + 1, y, z )] - curlMagnitude[index( x - 1, y, z )],
                    curlMagnitude[index( x, y + 1, z )] - curlMagnitude[index( x, y - 1, z )],
                    curlMagnitude[index( x, y, z + 1 )] - curlMagnitude[index( x, y, z - 1 )] };
                const auto direction{ gradient / glm::max( glm::length( gradient ), 1e-6f ) };
                velocity[i] += dt * description.mVorticity * glm::cross( direction, curl[i] );
                velocity[i].y += dt * description.mBuoyancy * ( temperature[i] + density[i] * .5f ) * ( bank ? 3.0f : 8.0f );
                velocity[i].x += dt * description.mWindShear * ( f32( y ) / size - .3f );
                velocity[i] *= .995f;
                // A one-cell CFL bound keeps bake detail consistent when the
                // artist increases buoyancy on the same coarse grid.
                velocity[i] *= glm::min( 1.0f, 1.0f / glm::max( glm::length( velocity[i] ) * dt, 1e-6f ) );
            } );
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                divergence[i] = .5f * ( velocity[index( x + 1, y, z )].x - velocity[index( x - 1, y, z )].x +
                                          velocity[index( x, y + 1, z )].y - velocity[index( x, y - 1, z )].y +
                                          velocity[index( x, y, z + 1 )].z - velocity[index( x, y, z - 1 )].z );
            } );
            std::fill( pressure.begin(), pressure.end(), 0.0f );
            for ( u32 iteration{}; iteration < description.mPressureIterations; ++iteration ) {
                cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                    nextPressure[i] = ( pressure[interiorIndex( x + 1, y, z )] + pressure[interiorIndex( x - 1, y, z )] +
                                          pressure[interiorIndex( x, y + 1, z )] + pressure[interiorIndex( x, y - 1, z )] +
                                          pressure[interiorIndex( x, y, z + 1 )] + pressure[interiorIndex( x, y, z - 1 )] - divergence[i] ) /
                                      6;
                } );
                pressure.swap( nextPressure );
            }
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                velocity[i] -= .5f * float3{
                    pressure[interiorIndex( x + 1, y, z )] - pressure[interiorIndex( x - 1, y, z )],
                    pressure[interiorIndex( x, y + 1, z )] - pressure[interiorIndex( x, y - 1, z )],
                    pressure[interiorIndex( x, y, z + 1 )] - pressure[interiorIndex( x, y, z - 1 )]
                };
                const auto backtrace{ float3{ x, y, z } - velocity[i] * dt };
                nextDensity[i] = sample( density, backtrace );
                nextTemperature[i] = sample( temperature, backtrace );
                nextVapor[i] = sample( vapor, backtrace );
            } );
            // A forward/backward error estimate restores detail lost by first-
            // order advection. Clamp to the departure stencil to avoid ringing.
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                reverseDensity[i] = sample( nextDensity, float3{ x, y, z } + velocity[i] * dt );
            } );
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                const auto departure{ glm::ivec3{ glm::floor( glm::clamp( float3{ x, y, z } - velocity[i] * dt,
                    float3{}, float3{ size - 1.001f } ) ) } };
                f32 lower{ 1 };
                f32 upper{};
                for ( i32 dz{}; dz < 2; ++dz ) {
                    for ( i32 dy{}; dy < 2; ++dy ) {
                        for ( i32 dx{}; dx < 2; ++dx ) {
                            const auto v{ density[index( departure.x + dx, departure.y + dy, departure.z + dz )] };
                            lower = glm::min( lower, v );
                            upper = glm::max( upper, v );
                        }
                    }
                }
                f32 liquid{ glm::clamp( nextDensity[i] + .5f * ( density[i] - reverseDensity[i] ), lower, upper ) };
                f32 heat{ nextTemperature[i] - dt * description.mCooling * glm::max( velocity[i].y, 0.0f ) / size };
                const f32 saturation{ glm::clamp( .55f + heat * .35f - f32( y ) / size * .25f, .1f, 1.0f ) };
                const f32 condensed{ glm::min( glm::max( nextVapor[i] - saturation, 0.0f ),
                    glm::max( nextVapor[i] - saturation, 0.0f ) * description.mCondensation * dt ) };
                const f32 evaporated{ glm::min( liquid, glm::max( saturation - nextVapor[i], 0.0f ) * description.mEvaporation * dt ) };
                const f32 injection{ step < description.mSteps / 3 ? source[i] * .04f : 0 };
                nextDensity[i] = glm::clamp( liquid * .997f + condensed - evaporated + injection, 0.0f, 1.0f );
                nextVapor[i] = glm::clamp( nextVapor[i] - condensed + evaporated, 0.0f, 1.0f );
                nextTemperature[i] = glm::clamp( heat + ( condensed - evaporated ) * .4f, 0.0f, 2.0f );
            } );
            density.swap( nextDensity );
            temperature.swap( nextTemperature );
            vapor.swap( nextVapor );
        }

        if ( bank ) {
            const auto unshaped{ density };
            const bool cirrus{ description.mCloudForm == CloudForm::eCirrus };
            const f32 thickness{ cirrus ? .18f : description.mCloudForm == CloudForm::eStratus ? .28f
                                                                                               : .5f };
            const float3 centre{ as<f32>( size ) * .5f, as<f32>( size ) * .4f, as<f32>( size ) * .5f };

            // Retain the simulated curls while authoring a flatter or streaked
            // density snapshot. Runtime consumes the resulting authored volume fields.
            cells( [&]( i32 x, i32 y, i32 z, usize i ) {
                float3 p{ float3{ x, y, z } - centre };
                p.y /= thickness;
                if ( cirrus ) {
                    p.x = p.x * .45f - p.y * .3f;
                    p.z *= 1.6f;
                }
                density[i] = sample( unshaped, p + centre );
            } );
        }

        // Leave a truly empty border for interpolation and distance-field
        // support before deriving the authored volume channels.
        cells( [&]( i32 x, i32 y, i32 z, usize i ) {
            const f32 edge{ as<f32>( glm::min( glm::min( x, size - 1 - x ),
                glm::min( glm::min( y, size - 1 - y ), glm::min( z, size - 1 - z ) ) ) ) };
            density[i] = glm::clamp( density[i] * glm::smoothstep( 1.0f, 3.0f, edge ), 0.0f, 1.0f );
        } );
        auto voxels{ BuildVolume( uint3{ description.mResolution }, density, description.mDetailType, description.mProfileDepth ) };
        return { uint3{ description.mResolution }, eastl::move( density ), description.mCloudForm, eastl::move( voxels ) };
    }

    // =================================================
    // Shadows
    // =================================================

    // A sun turning more than about 0.8 degrees redraws every cascade.
    static constexpr f32 kShadowSunCosine{ 0.9999f };
    static constexpr u32 kAllCascades{ ( 1u << kCloudShadowCascades ) - 1u };
    static constexpr u32 kImageGroupSide{ 8 };

    auto CloudsModule::PrepareShadowMap() -> void {
        bool casts{};

        for ( const auto &cloud: mClouds ) {
            casts |= ( cloud.mRecord.mFlags & kCloudCastsShadows ) != 0;
        }

        // A path-traced view without grass registers no lighting passes: nothing writes the map.
        if ( !mLightingRegistered || !mSettings.mCastSurfaceShadows || !casts ) {
            mFrame.mShadow.mEnabled = 0;
            mShadowUpdates = 0;
            mShadowReset = true;

            return;
        }

        const float3 toSun{ glm::normalize( float3{ mFrame.mSunDirection } ) };
        mShadowReset |= glm::dot( toSun, mShadowSun ) < kShadowSunCosine || mResetLighting;
        mShadowSun = toSun;

        // Keep the texture IDs written by the upload; rebuild the basis and the cascades.
        auto record{ BuildCloudShadowBasis( toSun ) };
        record.mOpticalDepth = mFrame.mShadow.mOpticalDepth;
        record.mDepth = mFrame.mShadow.mDepth;
        record.mSampler = mFrame.mShadow.mSampler;
        record.mEnabled = 1;

        const float3 camera{ mFrame.mCamera };
        u32 updates{ mShadowReset ? kAllCascades : 0u };

        for ( u32 cascade{}; cascade < kCloudShadowCascades; ++cascade ) {
            const f32 halfExtent{ GetCloudShadowHalfExtent( mSettings.mShadowMapRange, cascade ) };

            // Distance in the sun's plane only: moving along the sun changes nothing in the map.
            const float3 offset{ camera - mShadowCenters[cascade] };
            const float3 planar{ offset - toSun * glm::dot( offset, toSun ) };

            if ( mShadowReset || glm::length( planar ) > halfExtent * kCloudShadowRecentre ) {
                mShadowCenters[cascade] = SnapCloudShadowCenter( record, camera, halfExtent, mSettings.mShadowMapResolution );
                updates |= 1u << cascade;
            }

            record.mCascades[cascade] = float4{ mShadowCenters[cascade], halfExtent };
        }

        // One more cascade per frame, in turn, keeps drifting clouds' shadows current.
        updates |= 1u << mShadowCascade;
        mShadowCascade = ( mShadowCascade + 1 ) % kCloudShadowCascades;

        mFrame.mShadow = record;
        mShadowUpdates = updates;
        mShadowReset = false;
    }

    // Matches CloudsParameters in Clouds_Common.slang.
    struct CloudShadowParameters {
        SPointer mFrame{};
        SPointer mCamera{};
        u32 mOutput{};
        u32 mMetadata{};
        u32 mInput{};
        u32 mInputMetadata{};
        u32 mHistory{};
        u32 mHistoryMetadata{};
        u32 mDepth{};
        u32 mVolume{};// The cascade to write.
    };

    auto CloudsModule::RegisterShadowMap( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Clouds_ShadowMapPipeline", "CloudsShadowMap_Comp.slang" ) };

        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        auto task{ FGTask::Compute( "Pass_Clouds_ShadowMap", kPassGroup ) };

        for ( const auto handle: { clouds.mFrame, clouds.mModels, clouds.mInteractions, clouds.mHullPlanes, clouds.mPaths, clouds.mDistanceFields } ) {
            task.Reads( handle );
        }

        for ( const auto handle: { clouds.mDetailNoise, clouds.mShapeNoise, clouds.mWeatherMap } ) {
            task.Reads( handle );
        }

        for ( const auto &volume: clouds.mVolumes ) {
            task.Reads( volume.mField );
        }

        // Cascades not written this frame keep their contents.
        graph.AddTask( task.Writes( clouds.mShadowOpticalDepth )
            .Writes( clouds.mShadowDepth )
            .RunsWhen( [this] { return mFrame.mShadow.mEnabled != 0 && mShadowUpdates != 0; } )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                const u32 side{ glm::max( mSettings.mShadowMapResolution, 1u ) };
                const u32 groups{ ( side + kImageGroupSide - 1 ) / kImageGroupSide };
                CloudShadowParameters parameters{
                    .mFrame = ctx.GetAddress( clouds.mFrame ),
                    .mOutput = ctx.GetUAV( clouds.mShadowOpticalDepth ),
                    .mMetadata = ctx.GetUAV( clouds.mShadowDepth ),
                };

                ctx.Bind( pipeline );

                for ( u32 cascade{}; cascade < kCloudShadowCascades; ++cascade ) {
                    if ( ( mShadowUpdates & ( 1u << cascade ) ) == 0 ) {
                        continue;
                    }

                    parameters.mVolume = cascade;
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( groups, groups, 1 );
                }
            } ) );
    }

    // =================================================
    // Light
    // =================================================

    static constexpr u64 kHashOffset{ 1469598103934665603ull };
    static constexpr u64 kHashPrime{ 1099511628211ull };

    template<typename T>
    static auto HashInto( u64 hash, const T &value ) -> u64 {
        const auto *bytes{ reinterpret_cast<const ubyte *>( &value ) };

        for ( usize index{}; index < sizeof( T ); ++index ) {
            hash = ( hash ^ bytes[index] ) * kHashPrime;
        }

        return hash;
    }

    // A lightning flash outranks every scene light, and its point light grows with its radius:
    // intensity * r^2 / 100.
    static constexpr f32 kFlashPriority{ std::numeric_limits<f32>::max() };
    static constexpr f32 kFlashIntensityScale{ 0.01f };
    static constexpr f32 kSpotSourceRadius{ 0.1f };
    static constexpr f32 kMinimumPriorityDistanceSquared{ 1.0f };
    static constexpr f32 kMinimumDeterminant{ 1e-12f };

    // A local light lights the clouds when its sphere reaches any cloud box. The sphere is mapped
    // conservatively into each box's local space through the lengths of the inverse's rows.
    auto CloudsModule::PrepareLocalLighting() -> void {
        struct Candidate {
            CloudLocalLight mLight{};
            f32 mPriority{};
            u64 mGuid{};
        };

        eastl::vector<Candidate> candidates{};

        const auto add{ [&]( const CloudLocalLight &light, u64 guid, bool flash ) {
            const float3 position{ light.mPositionRange };
            const f32 radius{ light.mPositionRange.w };

            if ( radius <= 0 || light.mColorIntensity.w <= 0 || mClouds.empty() ) {
                return;
            }

            bool reaches{};

            for ( const auto &cloud: mClouds ) {
                const auto &inverse{ cloud.mRecord.mWorldToLocal };
                const float3 local{ inverse * float4{ position, 1 } };
                const float3 reach{ radius * glm::length( float3{ inverse[0][0], inverse[1][0], inverse[2][0] } ),
                    radius * glm::length( float3{ inverse[0][1], inverse[1][1], inverse[2][1] } ),
                    radius * glm::length( float3{ inverse[0][2], inverse[1][2], inverse[2][2] } ) };

                reaches |= glm::all( glm::lessThanEqual( glm::abs( local ), reach + 0.5f ) );
            }

            if ( !reaches ) {
                return;
            }

            // Brightest first, by peak channel intensity over squared distance to the camera.
            const float3 delta{ position - float3{ mFrame.mCamera } };
            const f32 brightness{ glm::max( light.mColorIntensity.x, glm::max( light.mColorIntensity.y, light.mColorIntensity.z ) ) * light.mColorIntensity.w };
            const f32 priority{ flash ? kFlashPriority : brightness / glm::max( glm::dot( delta, delta ), kMinimumPriorityDistanceSquared ) };

            candidates.push_back( { light, priority, guid } );
        } };

        for ( u32 index{}; index < mClouds.size(); ++index ) {
            const auto &record{ mClouds[index].mRecord };
            CloudLocalLight light{
                .mPositionRange = record.mLightningPositionRadius,
                .mColorIntensity = record.mLightningColorIntensity,
                .mParameters = float4{ 0, 1, 0, 0 },
                .mControl = uint4{ as<u32>( CloudLightType::ePoint ), 1, 0, 0 },
            };

            light.mColorIntensity.w *= light.mPositionRange.w * light.mPositionRange.w * kFlashIntensityScale;
            add( light, index, true );
        }

        for ( const auto [entity, tag, transform, component]: mScene->GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            const auto type{ component.GetActiveType() };

            if ( !tag.IsActive() || ( type != LightType::ePoint && type != LightType::eSpot ) ) {
                continue;
            }

            const auto world{ transform.GetWorldTransform() };
            CloudLocalLight light{ .mPositionRange = float4{ float3{ world[3] }, 0 } };

            if ( type == LightType::ePoint ) {
                const auto &source{ component.Get<PointLight>() };
                light.mPositionRange.w = source.GetRadius();
                // Luminous intensity in shader units ( GetShaderIntensity, LightUnits.hh ).
                light.mColorIntensity = float4{ source.GetColor(), GetShaderIntensity( source ) };
                light.mParameters.y = source.GetSourceRadius();
                light.mControl = uint4{ as<u32>( CloudLightType::ePoint ), source.IsShadowCaster() ? 1u : 0u, 0, 0 };
            }
            else {
                const auto &source{ component.Get<SpotLight>() };
                light.mPositionRange.w = source.GetRadius();
                light.mDirectionOuter = float4{ source.GetWorldDirection( world ), source.GetOuterCutOff() };
                light.mColorIntensity = float4{ source.GetColor(), GetShaderIntensity( source ) };
                light.mParameters = float4{ source.GetCutOff(), kSpotSourceRadius, 0, 0 };
                light.mControl = uint4{ as<u32>( CloudLightType::eSpot ), source.IsShadowCaster() ? 1u : 0u, 0, 0 };
            }

            add( light, tag.GetGuid(), false );
        }

        eastl::sort( candidates.begin(), candidates.end(), []( const auto &a, const auto &b ) {
            return a.mPriority != b.mPriority ? a.mPriority > b.mPriority : a.mGuid < b.mGuid;
        } );

        u64 hash{ kHashOffset };

        for ( usize index{}; index < glm::min<usize>( candidates.size(), kMaxCloudLocalLights ); ++index ) {
            auto light{ candidates[index].mLight };

            // Local-light mesh-shadow records follow the clouds' sun records.
            light.mControl.z = mCapacity + as<u32>( index );
            mLocalLights.push_back( light );
            hash = HashInto( hash, light );
        }

        if ( hash != mLocalLightHash || !mBolts.empty() ) {
            mFrame.mHistoryValid = 0;
        }

        mLocalLightHash = hash;
        mFrame.mLocalLightCount = as<u32>( mLocalLights.size() );
        mFrame.mBoltCount = as<u32>( mBolts.size() );
    }

    // ---------------------------------------------------------------------------------------------
    // Interactions
    // ---------------------------------------------------------------------------------------------

    // Hulls keep at most 16 vertices: at most 2 * 16 - 4 = 28 faces, within the 32 planes.
    static constexpr u32 kHullMaxVertices{ 16 };
    static constexpr f32 kHullTolerance{ 1e-3f };
    static constexpr f32 kMinimumHullExtent{ 1e-4f };

    // The hull of an entity's mesh collision vertices, cached until the mesh changes.
    auto CloudsModule::GetHull( entt::entity entity, u64 guid ) -> const CloudHull * {
        const auto *mesh{ mScene->GetRegistry().try_get<scene::MeshComponent>( entity ) };

        if ( !mesh || !mesh->GetMesh() ) {
            return nullptr;
        }

        const auto &vertices{ mesh->GetMesh()->GetCollisionVertices() };

        if ( vertices.size() < 4 ) {
            return nullptr;
        }

        auto &hull{ mHulls[guid] };

        if ( hull.mSource == mesh->GetMesh() && hull.mVertexCount == vertices.size() ) {
            return hull.mPlanes.empty() ? nullptr : &hull;
        }

        hull = CloudHull{ .mSource = mesh->GetMesh(), .mVertexCount = vertices.size() };
        hull.mMinimum = float3{ std::numeric_limits<f32>::max() };
        hull.mMaximum = float3{ std::numeric_limits<f32>::lowest() };

        for ( const auto &vertex: vertices ) {
            hull.mMinimum = glm::min( hull.mMinimum, vertex );
            hull.mMaximum = glm::max( hull.mMaximum, vertex );
        }

        // Quickhull ( Barber, Dobkin and Huhdanpaa, "The Quickhull Algorithm for Convex Hulls",
        // ACM TOMS 1996 ), simplified to at most kHullMaxVertices: each face gives a plane n.x = d.
        for ( const auto &plane: math::BuildConvexHullPlanes( vertices, kHullMaxVertices, kHullTolerance ) ) {
            if ( hull.mPlanes.size() >= kMaxCloudHullPlanes ) {
                break;
            }

            hull.mPlanes.push_back( plane );
        }

        return hull.mPlanes.empty() ? nullptr : &hull;
    }

    // Interaction shapes overlapping the clouds' bounds, in GUID order, at most 64.
    auto CloudsModule::PrepareInteractions() -> void {
        const auto &registry{ mScene->GetRegistry() };
        eastl::vector<entt::entity> entities{};

        for ( const auto [entity, tag, transform, interaction]: registry.view<scene::TagComponent, scene::TransformComponent, scene::CloudInteractionComponent>().each() ) {
            if ( tag.IsActive() && interaction.IsEnabled() && interaction.GetStrength() > 0 ) {
                entities.push_back( entity );
            }
        }

        eastl::sort( entities.begin(), entities.end(), [&]( auto a, auto b ) {
            return registry.get<scene::TagComponent>( a ).GetGuid() < registry.get<scene::TagComponent>( b ).GetGuid();
        } );

        u64 hash{ kHashOffset };

        for ( const auto entity: entities ) {
            if ( mInteractions.size() == kMaxCloudInteractions ) {
                break;
            }

            const auto &interaction{ registry.get<scene::CloudInteractionComponent>( entity ) };
            const auto guid{ registry.get<scene::TagComponent>( entity ).GetGuid() };
            const auto entityWorld{ registry.get<scene::TransformComponent>( entity ).GetWorldTransform() };
            const bool hullShape{ interaction.GetShape() == CloudInteractionShape::eConvexHull };
            const CloudHull *hull{ hullShape ? GetHull( entity, guid ) : nullptr };

            if ( hullShape && !hull ) {
                continue;
            }

            // A hull's box is its mesh's bounds; the other shapes fill a box of their dimensions.
            const float3 center{ hull ? ( hull->mMinimum + hull->mMaximum ) * 0.5f : float3{ 0 } };
            const float3 size{ hull ? glm::max( hull->mMaximum - hull->mMinimum, float3{ kMinimumHullExtent } ) : interaction.GetDimensions() };
            const auto world{ entityWorld * glm::translate( float4x4{ 1 }, center ) * glm::scale( float4x4{ 1 }, size ) };

            if ( glm::abs( glm::determinant( world ) ) < kMinimumDeterminant ) {
                continue;
            }

            const float3 position{ world[3] };
            const float3 extent{ ( glm::abs( float3{ world[0] } ) + glm::abs( float3{ world[1] } ) + glm::abs( float3{ world[2] } ) ) * 0.5f };

            if ( glm::any( glm::lessThan( position + extent, float3{ mFrame.mBoundsMin } ) ) || glm::any( glm::greaterThan( position - extent, float3{ mFrame.mBoundsMax } ) ) ) {
                continue;
            }

            CloudInteractionRecord record{
                .mWorldToLocal = glm::inverse( world ),
                .mParameters = float4{ as<f32>( interaction.GetShape() ), interaction.GetStrength(), interaction.GetFeather(), 0 },
            };

            // Mesh-space planes n.q = d become unit-box planes through q = center + size p:
            // ( n size ).p = d - n.center, rescaled to a unit normal.
            if ( hull ) {
                record.mHullPlanes = mHullPlanes.size() * sizeof( float4 );
                record.mParameters.w = as<f32>( hull->mPlanes.size() );

                for ( const auto &plane: hull->mPlanes ) {
                    const float3 normal{ float3{ plane } * size };
                    const f32 length{ glm::length( normal ) };
                    mHullPlanes.push_back( float4{ normal / length, ( plane.w - glm::dot( float3{ plane }, center ) ) / length } );
                }

                hash = HashInto( hash, hull->mPlanes.size() );
            }

            mInteractions.push_back( record );
            hash = HashInto( hash, record.mWorldToLocal );
            hash = HashInto( hash, record.mParameters );
        }

        if ( hash != mInteractionHash ) {
            mFrame.mHistoryValid = 0;
            mResetLighting = true;
            mShadowReset = true;
            mFrame.mResetLighting = 1;
        }

        mInteractionHash = hash;
        mFrame.mInteractionCount = as<u32>( mInteractions.size() );
    }

    // ---------------------------------------------------------------------------------------------
    // Mesh shadows for the clouds
    // ---------------------------------------------------------------------------------------------

    // Frames a mesh-shadow map is reused before it is redrawn, for moving casters.
    static constexpr u32 kMeshShadowRefreshFrames{ 8 };

    // Depth biases: sun maps in their depth units, local maps relative to the light's range.
    static constexpr f32 kSunShadowBias{ 0.05f };
    static constexpr f32 kLocalShadowBias{ 0.01f };

    auto CloudsModule::RegisterMeshLighting( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<CloudsModuleInfo>() };

        // New graph textures hold no depth yet.
        mShadowCache.assign( ( mCapacity + kMaxCloudLocalLights ) * kCloudCubeFaces, ShadowCacheEntry{} );

        const auto buffer{ [&]( cstr name, usize size ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( size )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        } };

        info.mLocalLights = buffer( "Clouds_LocalLights", kMaxCloudLocalLights * sizeof( CloudLocalLight ) );
        info.mMeshShadows = buffer( "Clouds_MeshShadows", ( mCapacity + kMaxCloudLocalLights ) * sizeof( CloudMeshShadow ) );
        info.mBolts = buffer( "Clouds_Bolts", kMaxCloudBoltSegments * sizeof( CloudBoltSegment ) );

        const auto map{ [&]( const eastl::string &name, u32 size ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name.c_str() )
                .SetWidth( size )
                .SetHeight( size )
                .SetFormat( Format::eD32 )
                .SetUsage( TextureUsageFlagsBits::DepthTarget | TextureUsageFlagsBits::ShaderResource ) );
        } };

        for ( u32 index{}; index < mCapacity; ++index ) {
            info.mSunMaps[index] = map( string::Format( "Clouds_SunMesh_{}", index ), kCloudSunMapSize );
        }

        for ( u32 light{}; light < kMaxCloudLocalLights; ++light ) {
            for ( u32 face{}; face < kCloudCubeFaces; ++face ) {
                info.mLocalMaps[light][face] = map( string::Format( "Clouds_LocalMesh_{}_{}", light, face ), kCloudLocalMapSize );
            }
        }

        {
            auto task{ FGTask::Transfer( "Pass_Clouds_LightUpload", kPassGroup ) };

            for ( const auto handle: { info.mFrame, info.mLocalLights, info.mMeshShadows, info.mBolts } ) {
                task.CopyDestination( handle );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, Blackboard &b ) {
                UploadMeshLighting( ctx, b );
            } ) );
        }

        // Every redrawn map is a view of one GPU caster cull; UploadMeshLighting picks the views.
        mCasters.SetCondition( [this] { return mGeometry && !mClouds.empty(); } );
        mCasters.Register( graph, "Clouds_Casters", kPassGroup, mCapacity + kMaxCloudLocalLights * kCloudCubeFaces, GeometryDrawSet::eLight, info.mMeshShadows );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            views.assign( mCasterViews.begin(), mCasterViews.end() );
        } );

        // Sun maps store projected z, so they need no depth export and keep early depth.
        const auto pipelines{ CreateShadowCasterPipelines( graph, "Clouds_MeshShadow" ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto task{ FGTask::Raster( "Pass_Clouds_MeshShadows", kPassGroup ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            task.DepthAttachment( info.mSunMaps[index] );
        }

        for ( const auto &faces: info.mLocalMaps ) {
            for ( const auto handle: faces ) {
                task.DepthAttachment( handle );
            }
        }

        task.Reads( FGPipelineStage::eVertexShader, info.mMeshShadows )
            .IndexBuffer( scene.mIndexBuffer )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer );

        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
        mCasters.Use( task, FGPipelineStage::eVertexShader );

        graph.AddTask( task.RunsWhen( [this] { return mGeometry && !mClouds.empty(); } )
            .Executes( [this, pipelines]( RasterContext &ctx, Blackboard &b ) {
            const auto &scene{ b.Get<GeometrySceneInfo>() };
            const auto &info{ b.Get<CloudsModuleInfo>() };

            ShadowDrawParameters parameters{
                .mRecords = ctx.GetAddress( info.mMeshShadows ),
                .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
            };

            for ( const auto &view: mShadowViews ) {
                if ( !view.mRender ) {
                    continue;
                }

                parameters.mRecord = view.mRecord;
                parameters.mFace = view.mFace;

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ 0, as<i32>( view.mSize ), 0, as<i32>( view.mSize ) } )
                    .AddDepthTarget( view.mTarget, LoadOp::eClear ) );
                ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, f32( view.mSize ), 0, f32( view.mSize ), 0, 1 } ) );

                // Records below the capacity are sun maps; local lights store radial depth.
                ( void )DrawShadowCasters( ctx, scene, mCasters, view.mView, view.mRecord < mCapacity ? pipelines.mDirectional : pipelines.mLocal, parameters );
                ctx.EndRender();
            }
        } ) );

        RegisterLocalLighting( graph );
    }

    auto CloudsModule::UploadMeshLighting( TransferContext &ctx, Blackboard &b ) -> void {
        const auto &info{ b.Get<CloudsModuleInfo>() };
        const auto casterRevision{ mGeometry ? mGeometry->GetContentRevision() : u64{} };

        mMeshShadows.assign( mCapacity + kMaxCloudLocalLights, CloudMeshShadow{} );
        mShadowViews.clear();
        mCasterViews.clear();

        const auto add{ [&]( u32 record, u32 face, FGTextureHandle target, u32 size ) {
            auto &shadow{ mMeshShadows[record] };
            shadow.mTextureIDs[face] = ctx.GetSRV( target );
            ShadowView view{ .mTarget = target, .mRecord = record, .mFace = face, .mSize = size };

            auto &cache{ mShadowCache[record * kCloudCubeFaces + face] };
            const bool reusable{ cache.mValid && cache.mViewProjection == shadow.mViewProjection[face] && cache.mCasterRevision == casterRevision &&
                                 cache.mAge < kMeshShadowRefreshFrames };

            if ( reusable ) {
                ++cache.mAge;
                view.mRender = false;
            }
            else if ( !mGeometry ) {
                // Nothing is drawn without geometry, so nothing is cached either.
                cache = ShadowCacheEntry{};
            }
            else {
                cache = ShadowCacheEntry{ .mViewProjection = shadow.mViewProjection[face], .mCasterRevision = casterRevision, .mValid = true };
            }

            if ( view.mRender && mGeometry ) {
                view.mView = as<u32>( mCasterViews.size() );
                mCasterViews.push_back( MakeGeometryCullView( shadow.mViewProjection[face] ) );
            }

            mShadowViews.push_back( view );
        } };

        for ( u32 index{}; index < mClouds.size(); ++index ) {
            const auto &record{ mClouds[index].mRecord };

            if ( ( record.mFlags & kCloudReceivesShadows ) == 0 ) {
                continue;
            }

            auto &shadow{ mMeshShadows[index] };
            shadow.mFaceCount = 1;
            shadow.mViewProjection[0] = BuildCloudSunShadow( record.mLocalToWorld, float3{ mFrame.mSunDirection }, kCloudSunMapSize, mSettings.mMaxDistance );

            // The bias is in projected depth: scale a fixed distance by the matrix's depth row.
            const auto &matrix{ shadow.mViewProjection[0] };
            shadow.mBias.x = kSunShadowBias * glm::length( float3{ matrix[0].z, matrix[1].z, matrix[2].z } );

            add( index, 0, info.mSunMaps[index], kCloudSunMapSize );
        }

        for ( u32 index{}; index < mLocalLights.size(); ++index ) {
            const auto &light{ mLocalLights[index] };

            if ( light.mControl.y == 0 ) {
                continue;
            }

            const bool point{ light.mControl.x == as<u32>( CloudLightType::ePoint ) };
            const u32 record{ mCapacity + index };
            auto &shadow{ mMeshShadows[record] };
            shadow.mLightType = as<i32>( light.mControl.x );
            shadow.mPositionRange = light.mPositionRange;
            shadow.mFaceCount = point ? kCloudCubeFaces : 1;
            shadow.mBias.x = kLocalShadowBias / light.mPositionRange.w;

            for ( u32 face{}; face < shadow.mFaceCount; ++face ) {
                shadow.mViewProjection[face] = BuildCloudLocalShadow( float3{ light.mPositionRange }, float3{ light.mDirectionOuter }, light.mPositionRange.w,
                    light.mDirectionOuter.w, face, point );
                add( record, face, info.mLocalMaps[index][face], kCloudLocalMapSize );
            }
        }

        if ( mGeometry ) {
            if ( casterRevision != mCasterRevision ) {
                mFrame.mHistoryValid = 0;
            }

            mCasterRevision = casterRevision;
        }

        ctx.Upload( info.mFrame, 0, &mFrame, sizeof( mFrame ) );
        ctx.Upload( info.mMeshShadows, 0, mMeshShadows.data(), mMeshShadows.size() * sizeof( CloudMeshShadow ) );

        if ( !mLocalLights.empty() ) {
            ctx.Upload( info.mLocalLights, 0, mLocalLights.data(), mLocalLights.size() * sizeof( CloudLocalLight ) );
        }

        if ( !mBolts.empty() ) {
            ctx.Upload( info.mBolts, 0, mBolts.data(), mBolts.size() * sizeof( CloudBoltSegment ) );
        }
    }

    // Matches CloudsParameters in Clouds_Common.slang.
    struct CloudLightParameters {
        SPointer mFrame{};
        SPointer mCamera{};
        u32 mOutput{};
        u32 mMetadata{};
        u32 mInput{};
        u32 mInputMetadata{};
        u32 mHistory{};
        u32 mHistoryMetadata{};
        u32 mDepth{};
        u32 mVolume{};
    };

    static constexpr u32 kLocalCacheDivisor{ 4 };
    static constexpr u32 kBoltVertices{ 6 };// One quad per segment, two triangles.
    static constexpr u32 kVolumeGroupSide{ 4 };

    auto CloudsModule::RegisterLocalLighting( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Clouds_LocalLightingPipeline", "CloudsLocalLighting_Comp.slang" ) };

        for ( u32 index{}; index < mCapacity; ++index ) {
            const auto &info{ graph.GetData<CloudsModuleInfo>() };
            const auto &terrain{ graph.GetData<TerrainModuleInfo>() };
            auto task{ FGTask::Compute( string::Format( "Pass_Clouds_LocalLighting_{}", index ), kPassGroup ) };

            for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mHullPlanes, info.mPaths, info.mLocalLights, info.mMeshShadows, info.mDistanceFields,
                      terrain.mGrids, terrain.mHeights, terrain.mHoles, terrain.mHeightBounds } ) {
                task.Reads( handle );
            }

            for ( const auto handle: { info.mDetailNoise, info.mShapeNoise, info.mWeatherMap } ) {
                task.Reads( handle );
            }

            for ( const auto &volume: info.mVolumes ) {
                task.Reads( volume.mField );
            }

            for ( const auto &faces: info.mLocalMaps ) {
                for ( const auto handle: faces ) {
                    task.Reads( handle );
                }
            }

            graph.AddTask( task.Writes( info.mVolumes[index].mLocalLighting )
                .RunsWhen( [this, index] { return index < mClouds.size() && !mLocalLights.empty(); } )
                .Executes( [this, pipeline, index]( ComputeContext &ctx, Blackboard &b ) {
                    const auto size{ mFrame.mFieldSize / kLocalCacheDivisor };
                    const CloudLightParameters parameters{
                        .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                        .mOutput = ctx.GetUAV( b.Get<CloudsModuleInfo>().mVolumes[index].mLocalLighting ),
                        .mVolume = index,
                    };

                    ctx.Bind( pipeline );
                    ctx.SetParameters( parameters );
                    ctx.DispatchThreads( size, kVolumeGroupSide );
                } ) );
        }
    }

    // Bolts are additive ribbons on the shaded scene, before bloom and tone mapping.
    auto CloudsModule::RegisterBolts( FrameGraph &graph ) -> void {
        const auto blend{ BlendState{}.SetSrcColorFactor( BlendFactor::eOne ).SetDstColorFactor( BlendFactor::eOne ) };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_LightningPipeline" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetAlphaBlendState( blend )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "CloudsLightning_Vert.slang", FGStageType::eVertex )
            .PushShader( "CloudsLightning_Frag.slang", FGStageType::ePixel ) ) };

        const auto &info{ graph.GetData<CloudsModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        auto task{ FGTask::Raster( "Pass_Clouds_LightningBolts", kPassGroup ) };

        task.Reads( FGPipelineStage::eVertexShader, info.mFrame )
            .Reads( FGPipelineStage::eVertexShader, info.mBolts )
            .Reads( FGPipelineStage::eVertexShader, camera );

        for ( const auto handle: { info.mFrame, info.mModels, info.mInteractions, info.mHullPlanes, info.mPaths, info.mDistanceFields } ) {
            task.Reads( handle );
        }

        for ( const auto handle: { info.mDetailNoise, info.mShapeNoise, info.mWeatherMap } ) {
            task.Reads( handle );
        }

        for ( const auto &volume: info.mVolumes ) {
            task.Reads( volume.mField );
        }

        task.Reads( camera )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage );

        graph.AddTask( task.RunsWhen( [this] { return !mBolts.empty(); } )
            .Executes( [this, pipeline]( RasterContext &ctx, Blackboard &b ) {
            struct LightningParameters {
                SPointer mFrame{};
                SPointer mCamera{};
                u32 mDepth{};
                u32 mPadding{};
            };

            const LightningParameters parameters{
                .mFrame = ctx.GetAddress( b.Get<CloudsModuleInfo>().mFrame ),
                .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
            };

            const i32 width{ as<i32>( mFrame.mScreenSize.x ) };
            const i32 height{ as<i32>( mFrame.mScreenSize.y ) };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( Rect{ 0, width, 0, height } )
                .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, Color{}, LoadOp::eLoad ) );
            ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ 0, f32( width ), 0, f32( height ), 0, 1 } ) );
            ctx.Bind( pipeline );
            ctx.SetParameters( parameters );
            ctx.Draw( kBoltVertices, as<u32>( mBolts.size() ) );
            ctx.EndRender();
        } ) );
    }

}// namespace mikoto::graphics
