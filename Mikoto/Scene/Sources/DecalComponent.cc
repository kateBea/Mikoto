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
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <ankerl/unordered_dense.h>


#include <Core/YamlParser.hh>

#include <Filesystem/SavedPath.hh>

#include <Logging/Logger.hh>

#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/SpriteComponents.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    static constexpr core::i32 kDecalAssetVersion{ 1 };

    // Keys in a .mktdecal file, one per texture slot ( DecalTexture order ).
    static constexpr eastl::array<const char *, kDecalTextureCount> kTextureKeys{ "BaseColor", "Normal", "Orm", "Emission" };

    // The smallest box edge, so a decal never maps through a singular matrix.
    static constexpr core::f32 kMinDecalSize{ 1e-3f };

    static auto ReadFloat2( const yaml::Node &node, core::float2 fallback ) -> core::float2 {
        if ( !node || !node.IsSequence() || node.size() != 2 ) {
            return fallback;
        }

        return { node[0].as<core::f32>(), node[1].as<core::f32>() };
    }

    static auto ReadPath( const std::filesystem::path &folder, const yaml::Node &node ) -> filesystem::Path {
        return filesystem::Path{ filesystem::ResolveSavedPath( node.as<std::string>( "" ), folder ) };
    }

    static auto WritePath( const std::filesystem::path &folder, const filesystem::Path &path ) -> std::string {
        return path.IsEmpty() ? std::string{} : filesystem::MakeSavedPath( path.GetPathTyped<std::filesystem::path>(), folder );
    }

    auto DecalSettings::GetTexture( DecalTexture slot ) const -> const filesystem::Path & {
        return mTextures[static_cast<core::usize>( slot )];
    }

    auto DecalSettings::SetTexture( DecalTexture slot, const filesystem::Path &path ) -> void {
        mTextures[static_cast<core::usize>( slot )] = path;
    }

    // Read assets by normalized path. Save replaces an entry and counts a revision, so decals using
    // the file read it again.
    static auto GetAssetCache() -> ankerl::unordered_dense::map<std::string, eastl::shared_ptr<const DecalAsset>> & {
        static ankerl::unordered_dense::map<std::string, eastl::shared_ptr<const DecalAsset>> cache{};
        return cache;
    }

    static auto GetAssetKey( const filesystem::Path &path ) -> std::string {
        return path.GetPathTyped<std::filesystem::path>().lexically_normal().generic_string();
    }

    static core::u64 sAssetRevision{ 1 };

    auto DecalAsset::GetRevision() -> core::u64 {
        return sAssetRevision;
    }

    auto DecalAsset::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const DecalAsset> {
        auto &cache{ GetAssetCache() };
        const auto file{ path.GetPathTyped<std::filesystem::path>() };
        const auto key{ GetAssetKey( path ) };

        if ( const auto found{ cache.find( key ) }; found != cache.end() ) {
            return found->second;
        }

        std::error_code error{};
        if ( !std::filesystem::is_regular_file( file, error ) ) {
            return nullptr;
        }

        try {
            const auto document{ core::YamlParser::ParseFile( file.string() ) };
            if ( document["Decal"].as<core::i32>( 0 ) != kDecalAssetVersion ) {
                MKT_CORE_LOGGER_WARN( "Decal asset '{}' has an unknown version.", path.GetC_Str() );
                return nullptr;
            }

            auto asset{ eastl::make_shared<DecalAsset>() };
            auto &settings{ asset->mSettings };
            const auto folder{ std::filesystem::absolute( file ).parent_path() };
            asset->mPath = filesystem::Path{ file };

            for ( core::usize slot{}; slot < kDecalTextureCount; ++slot ) {
                settings.mTextures[slot] = ReadPath( folder, document[kTextureKeys[slot]] );
            }

            settings.mAlbedoMix = document["AlbedoMix"].as<core::f32>( settings.mAlbedoMix );
            settings.mNormalStrength = document["NormalStrength"].as<core::f32>( settings.mNormalStrength );
            settings.mEmissionStrength = document["EmissionStrength"].as<core::f32>( settings.mEmissionStrength );
            settings.mRoughness = document["Roughness"].as<core::f32>( settings.mRoughness );
            settings.mMetallic = document["Metallic"].as<core::f32>( settings.mMetallic );
            settings.mChannels = document["Channels"].as<core::u32>( settings.mChannels ) & kDecalChannelAll;
            settings.mAngleFadeStart = document["AngleFadeStart"].as<core::f32>( settings.mAngleFadeStart );
            settings.mAngleFadeEnd = document["AngleFadeEnd"].as<core::f32>( settings.mAngleFadeEnd );
            settings.mDepthFade = document["DepthFade"].as<core::f32>( settings.mDepthFade );
            settings.mTiling = ReadFloat2( document["Tiling"], settings.mTiling );
            settings.mOffset = ReadFloat2( document["Offset"], settings.mOffset );
            settings.mAffectsTransparent = document["AffectsTransparent"].as<bool>( settings.mAffectsTransparent );

            settings.mMaterial = ReadPath( folder, document["Material"] );

            if ( const auto frames{ document["Frames"] } ) {
                settings.mFrames = ReadDecalFrames( frames );
                settings.mFrames.mSheet = filesystem::Path{ filesystem::ResolveSavedPath( settings.mFrames.mSheet.GetC_Str(), folder ) };
            }

            cache[key] = asset;
            return asset;
        } catch ( const yaml::Exception &exception ) {
            MKT_CORE_LOGGER_WARN( "Decal asset '{}' cannot be read: {}", path.GetC_Str(), exception.what() );
            return nullptr;
        }
    }

    auto DecalAsset::Save( const filesystem::Path &path, const DecalSettings &settings ) -> bool {
        const auto file{ path.GetPathTyped<std::filesystem::path>() };
        const auto folder{ std::filesystem::absolute( file ).parent_path() };

        yaml::Emitter out{};
        out << yaml::kBeginMap;
        out << yaml::kKey << "Decal" << yaml::kValue << kDecalAssetVersion;

        for ( core::usize slot{}; slot < kDecalTextureCount; ++slot ) {
            out << yaml::kKey << kTextureKeys[slot] << yaml::kValue << WritePath( folder, settings.mTextures[slot] );
        }

        out << yaml::kKey << "AlbedoMix" << yaml::kValue << settings.mAlbedoMix;
        out << yaml::kKey << "NormalStrength" << yaml::kValue << settings.mNormalStrength;
        out << yaml::kKey << "EmissionStrength" << yaml::kValue << settings.mEmissionStrength;
        out << yaml::kKey << "Roughness" << yaml::kValue << settings.mRoughness;
        out << yaml::kKey << "Metallic" << yaml::kValue << settings.mMetallic;
        out << yaml::kKey << "Channels" << yaml::kValue << settings.mChannels;
        out << yaml::kKey << "AngleFadeStart" << yaml::kValue << settings.mAngleFadeStart;
        out << yaml::kKey << "AngleFadeEnd" << yaml::kValue << settings.mAngleFadeEnd;
        out << yaml::kKey << "DepthFade" << yaml::kValue << settings.mDepthFade;
        out << yaml::kKey << "Tiling" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << settings.mTiling.x << settings.mTiling.y << yaml::kEndSequence;
        out << yaml::kKey << "Offset" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << settings.mOffset.x << settings.mOffset.y << yaml::kEndSequence;
        out << yaml::kKey << "AffectsTransparent" << yaml::kValue << settings.mAffectsTransparent;
        out << yaml::kKey << "Material" << yaml::kValue << WritePath( folder, settings.mMaterial );
        out << yaml::kKey << "Frames" << yaml::kValue;
        WriteDecalFrames( out, settings.mFrames, WritePath( folder, settings.mFrames.mSheet ) );
        out << yaml::kEndMap;

        std::ofstream stream{ file, std::ios::binary | std::ios::trunc };
        stream << out.c_str();
        stream.close();

        GetAssetCache().erase( GetAssetKey( path ) );
        ++sAssetRevision;
        return static_cast<bool>( stream );
    }

    auto DecalAsset::GetSettings() const -> const DecalSettings & {
        return mSettings;
    }

    auto DecalAsset::GetPath() const -> const filesystem::Path & {
        return mPath;
    }

    auto DecalPlayback::Follow( const DecalComponent &decal ) -> void {
        if ( mLoadedAsset == decal.mAsset && mLoadedRevision == DecalAsset::GetRevision() ) {
            return;
        }

        mAsset = decal.mAsset.IsEmpty() ? nullptr : DecalAsset::Load( decal.mAsset );
        mLoadedAsset = decal.mAsset;
        mLoadedRevision = DecalAsset::GetRevision();
    }

    auto DecalPlayback::GetLook( const DecalComponent &decal ) const -> const DecalSettings & {
        return mAsset ? mAsset->GetSettings() : decal.mSettings;
    }

    // Frame f of a columns x rows grid, numbered left to right from the top.
    static auto GetGridFrameRect( core::u32 columns, core::u32 rows, core::u32 frame ) -> core::float4 {
        const core::float2 scale{ 1.0f / static_cast<core::f32>( columns ), 1.0f / static_cast<core::f32>( rows ) };
        const auto index{ frame % ( columns * rows ) };
        return { scale.x, scale.y, static_cast<core::f32>( index % columns ) * scale.x, static_cast<core::f32>( index / columns ) * scale.y };
    }

    auto GetDecalFrameRect( const DecalFrames &frames, core::i32 firstFrame, core::f32 seconds ) -> core::float4 {
        constexpr core::float4 kWholeImage{ 1.0f, 1.0f, 0.0f, 0.0f };

        if ( frames.mSource == DecalFrameSource::eNone ) {
            return kWholeImage;
        }

        // The flipbook's step: frame = first + floor( t * fps ), wrapped or held at the last.
        const auto count{ std::max( frames.mFrameCount, 1u ) };
        const auto played{ static_cast<core::u32>( std::max( seconds * frames.mFramesPerSecond, 0.0f ) ) };
        const auto step{ frames.mLoop ? played % count : std::min( played, count - 1 ) };

        if ( frames.mSource == DecalFrameSource::eGrid ) {
            const auto columns{ std::max( frames.mColumns, 1u ) };
            const auto rows{ std::max( frames.mRows, 1u ) };
            const auto first{ firstFrame >= 0 ? static_cast<core::u32>( firstFrame ) : frames.mFirstFrame };
            return GetGridFrameRect( columns, rows, first + step );
        }

        const auto sheet{ frames.mSheet.IsEmpty() ? nullptr : SpriteSheet::Load( frames.mSheet ) };
        if ( !sheet || sheet->GetFrames().empty() ) {
            return kWholeImage;
        }

        const auto sprites{ sheet->GetFrames() };
        core::usize first{ firstFrame >= 0 ? static_cast<core::usize>( firstFrame ) : frames.mFirstFrame };

        if ( firstFrame < 0 && !frames.mFrameName.empty() ) {
            if ( const auto *named{ sheet->Find( frames.mFrameName ) } ) {
                first = static_cast<core::usize>( named - sprites.data() );
            }
        }

        const auto &uv{ sprites[( first + step ) % sprites.size()].mUv };
        return { uv.z - uv.x, uv.w - uv.y, uv.x, uv.y };
    }

    static constexpr eastl::array<const char *, 3> kFrameSourceNames{ "None", "Grid", "Sheet" };

    auto WriteDecalFrames( yaml::Emitter &out, const DecalFrames &frames, const std::string &sheetPath ) -> void {
        out << yaml::kBeginMap;
        out << yaml::kKey << "Source" << yaml::kValue << kFrameSourceNames[static_cast<core::usize>( frames.mSource )];
        out << yaml::kKey << "Columns" << yaml::kValue << frames.mColumns;
        out << yaml::kKey << "Rows" << yaml::kValue << frames.mRows;
        out << yaml::kKey << "SheetPath" << yaml::kValue << sheetPath;
        out << yaml::kKey << "FrameName" << yaml::kValue << frames.mFrameName.c_str();
        out << yaml::kKey << "FirstFrame" << yaml::kValue << frames.mFirstFrame;
        out << yaml::kKey << "FrameCount" << yaml::kValue << frames.mFrameCount;
        out << yaml::kKey << "FramesPerSecond" << yaml::kValue << frames.mFramesPerSecond;
        out << yaml::kKey << "Loop" << yaml::kValue << frames.mLoop;
        out << yaml::kEndMap;
    }

    auto ReadDecalFrames( const yaml::Node &node ) -> DecalFrames {
        DecalFrames frames{};

        if ( !node || !node.IsMap() ) {
            return frames;
        }

        const auto source{ node["Source"].as<std::string>( kFrameSourceNames[0] ) };
        for ( core::usize index{}; index < kFrameSourceNames.size(); ++index ) {
            if ( source == kFrameSourceNames[index] ) {
                frames.mSource = static_cast<DecalFrameSource>( index );
            }
        }

        frames.mColumns = std::max( node["Columns"].as<core::u32>( frames.mColumns ), 1u );
        frames.mRows = std::max( node["Rows"].as<core::u32>( frames.mRows ), 1u );
        frames.mSheet = filesystem::Path{ node["SheetPath"].as<std::string>( "" ).c_str() };
        frames.mFrameName = node["FrameName"].as<std::string>( "" ).c_str();
        frames.mFirstFrame = node["FirstFrame"].as<core::u32>( frames.mFirstFrame );
        frames.mFrameCount = std::max( node["FrameCount"].as<core::u32>( frames.mFrameCount ), 1u );
        frames.mFramesPerSecond = std::max( node["FramesPerSecond"].as<core::f32>( frames.mFramesPerSecond ), 0.0f );
        frames.mLoop = node["Loop"].as<bool>( frames.mLoop );
        return frames;
    }


    // Box to world for a decal laid on a surface: its -Y against the surface normal, turned by the
    // rotation about it, scaled by its size.
    static auto GetSpawnTransform( const DecalSpawn &spawn ) -> core::float4x4 {
        const auto up{ glm::length( spawn.mNormal ) > 0.0f ? glm::normalize( spawn.mNormal ) : core::float3{ 0.0f, 1.0f, 0.0f } };
        const auto reference{ std::abs( up.y ) < 0.99f ? core::float3{ 0.0f, 1.0f, 0.0f } : core::float3{ 1.0f, 0.0f, 0.0f } };
        const auto x{ glm::normalize( glm::cross( reference, up ) ) };
        const auto z{ glm::cross( x, up ) };
        const auto turn{ glm::rotate( core::float4x4{ 1.0f }, glm::radians( spawn.mRotation ), core::float3{ 0.0f, 1.0f, 0.0f } ) };
        const auto size{ glm::max( spawn.mSize, core::float3{ kMinDecalSize } ) };

        core::float4x4 basis{ 1.0f };
        basis[0] = core::float4{ x, 0.0f };
        basis[1] = core::float4{ up, 0.0f };
        basis[2] = core::float4{ z, 0.0f };
        basis[3] = core::float4{ spawn.mPosition, 1.0f };

        return basis * turn * glm::scale( core::float4x4{ 1.0f }, size );
    }

    auto DecalPool::Spawn( const DecalSpawn &spawn ) -> core::u64 {
        if ( mCapacity == 0 ) {
            return 0;
        }

        // The oldest makes room.
        if ( mDecals.size() >= mCapacity ) {
            mDecals.erase( mDecals.begin() );
            mHandles.erase( mHandles.begin() );
        }

        PooledDecal decal{
            .mTransform = GetSpawnTransform( spawn ),
            .mLifetime = std::max( spawn.mLifetime, 0.0f ),
            .mFadeOut = std::max( spawn.mFadeOut, 0.0f ),
        };

        decal.mDecal.mAsset = spawn.mAsset;
        decal.mDecal.mSize = core::float3{ 1.0f };
        decal.mDecal.mTint = spawn.mTint;
        decal.mDecal.mSortOrder = spawn.mSortOrder;
        decal.mDecal.mLayers = spawn.mLayers;
        decal.mDecal.mFrame = spawn.mFrame;

        decal.mPlayback.Follow( decal.mDecal );
        mDecals.push_back( eastl::move( decal ) );
        mHandles.push_back( mNextHandle );
        return mNextHandle++;
    }

    auto DecalPool::Remove( core::u64 handle ) -> void {
        const auto found{ eastl::find( mHandles.begin(), mHandles.end(), handle ) };

        if ( found != mHandles.end() ) {
            const auto index{ static_cast<core::usize>( found - mHandles.begin() ) };
            mDecals.erase( mDecals.begin() + index );
            mHandles.erase( found );
        }
    }

    auto DecalPool::Clear() -> void {
        mDecals.clear();
        mHandles.clear();
    }

    auto DecalPool::Advance( core::f32 seconds ) -> void {
        for ( core::usize index{}; index < mDecals.size(); ) {
            auto &decal{ mDecals[index] };
            decal.mAge += seconds;
            decal.mPlayback.Follow( decal.mDecal );

            if ( decal.mLifetime > 0.0f && decal.mAge >= decal.mLifetime ) {
                mDecals.erase( mDecals.begin() + index );
                mHandles.erase( mHandles.begin() + index );
                continue;
            }

            ++index;
        }
    }

    auto DecalPool::SetCapacity( core::u32 capacity ) -> void {
        mCapacity = capacity;

        if ( mDecals.size() > capacity ) {
            const auto excess{ mDecals.size() - capacity };
            mDecals.erase( mDecals.begin(), mDecals.begin() + excess );
            mHandles.erase( mHandles.begin(), mHandles.begin() + excess );
        }
    }

    auto DecalPool::GetCapacity() const -> core::u32 {
        return mCapacity;
    }

    auto DecalPool::GetDecals() const -> eastl::span<const PooledDecal> {
        return { mDecals.data(), mDecals.size() };
    }

    auto DecalPool::GetFade( const PooledDecal &decal ) -> core::f32 {
        if ( decal.mLifetime <= 0.0f || decal.mFadeOut <= 0.0f ) {
            return 1.0f;
        }

        return std::clamp( ( decal.mLifetime - decal.mAge ) / decal.mFadeOut, 0.0f, 1.0f );
    }

    auto GetDecalPool( World &world ) -> DecalPool & {
        auto &context{ world.GetRegistry().ctx() };

        if ( auto *pool{ context.find<DecalPool>() } ) {
            return *pool;
        }

        return context.emplace<DecalPool>();
    }

    auto FindDecalPool( const World &world ) -> const DecalPool * {
        return world.GetRegistry().ctx().find<DecalPool>();
    }

}// namespace mikoto::scene
