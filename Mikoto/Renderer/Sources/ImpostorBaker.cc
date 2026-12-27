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

#include <mutex>

#include <EASTL/algorithm.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Renderer/Core/ImpostorBaker.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Passes/ThumbnailPasses.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    struct ImpostorBaker::Cooking {
        std::mutex mMutex{};
        asset::ImpostorPictures mPictures{};
        eastl::string mError{};
        bool mIsDone{};
    };

    ImpostorBaker::ImpostorBaker( rhi::IGpuDevice &device )
        : mDevice{ device } {
    }

    ImpostorBaker::~ImpostorBaker() = default;

    auto ImpostorBaker::Bake( asset::ModelHandle model, const asset::ImpostorDescription &description ) -> void {
        if ( model && !model->GetPath().IsEmpty() && !model->IsSkinned() ) {
            const auto path{ model->GetPath() };
            Bake( ImpostorSubject{ .mModel = eastl::move( model ), .mPath = path }, description );
        }
    }

    auto ImpostorBaker::Bake( ImpostorSubject subject, const asset::ImpostorDescription &description ) -> void {
        if ( IsBaking( subject.mPath ) ) {
            return;
        }

        if ( !mDevice.IsGraphicsApi( rhi::GraphicsAPI::eVulkan ) && !mDevice.IsGraphicsApi( rhi::GraphicsAPI::eD3D12 ) ) {
            mError = "Impostors need Vulkan or D3D12.";
            return;
        }

        auto job{ eastl::make_unique<Job>() };
        job->mSubject = eastl::move( subject );
        job->mDescription = description;
        RequestTextures( *job );
        mJobs.push_back( eastl::move( job ) );
        mError.clear();
    }

    // The materials' textures stream in on their own time; a picture taken before that would be gray.
    auto ImpostorBaker::RequestTextures( Job &job ) const -> void {
        const auto request{ [&]( const material::MapType type, const filesystem::Path &path ) {
            if ( !path.IsEmpty() ) {
                job.mTextures.push_back( asset::AssetRegistryService::Get()->Load<asset::Texture>( material::GetTextureLoad( type, path ) ) );
            }
        } };
        const auto &[model, materials, path]{ job.mSubject };

        for ( usize index{}; index < model->GetMeshNodeCount(); ++index ) {
            if ( index < materials.size() && materials[index] ) {
                for ( u32 type{}; type < as<u32>( material::MapType::eCount ); ++type ) {
                    request( as<material::MapType>( type ), materials[index]->GetTexturePath( as<material::MapType>( type ) ) );
                }

                continue;
            }

            for ( const auto &[texture, binding]: model->GetMeshNode( index ).GetProperties().mTextureBindings ) {
                if ( !binding.mTexture ) {
                    request( binding.mMapType, texture );
                }
            }
        }
    }

    auto ImpostorBaker::Draw( Job &job ) const -> void {
        static constexpr u32 kAnySize{ 16 };// the passes for thumbnails want one

        job.mPasses = eastl::make_unique<ThumbnailPasses>( job.mSubject.mModel, kAnySize, kAnySize );
        job.mPasses->SetMaterials( job.mSubject.mMaterials );
        job.mGraph = FrameGraph::Create( MKT_ADDRESSOF( mDevice ), RenderSystem::Get().GetShaderLibrary() );
        job.mPasses->RegisterUpload( *job.mGraph );
        job.mPasses->RegisterImpostor( *job.mGraph, job.mDescription );
        job.mGraph->Compile();
        job.mPasses->Prepare( {}, {}, true );
        job.mGraph->RegisterReadback( [&job]( Blackboard &, const FGResourceManager &resources ) {
            auto cooking{ eastl::make_shared<Cooking>() };
            cooking->mPictures = job.mPasses->ReadImpostor( resources );
            job.mCooking = eastl::move( cooking );
            job.mIsRead = true;
        } );
        job.mGraph->Execute();
        job.mIsDrawn = true;
    }

    auto ImpostorBaker::Advance( Job &job, eastl::vector<filesystem::Path> &finished ) -> bool {
        const auto isLoading{ []( const auto &request ) {
            return !asset::AssetRegistryService::Get()->IsTextureSettled( request, asset::Texture::kWholeSize );
        } };

        if ( !job.mIsDrawn ) {
            if ( !eastl::any_of( job.mTextures.begin(), job.mTextures.end(), isLoading ) ) {
                Draw( job );
            }

            return false;
        }

        if ( !job.mIsRead ) {
            job.mGraph->ExecuteReadbacks();

            if ( job.mIsRead ) {
                threading::TaskService::Get()->ExecuteWorkerTask( [cooking = job.mCooking, path = job.mSubject.mPath] {
                    eastl::string error{};

                    try {
                        const auto impostor{ asset::Impostor::Cook( cooking->mPictures ) };

                        if ( !impostor->Save( path ) ) {
                            error = "Cannot write the file of its pictures.";
                        }
                    } catch ( const std::exception &exception ) {
                        error = exception.what();
                    }

                    const std::lock_guard lock{ cooking->mMutex };
                    cooking->mError = eastl::move( error );
                    cooking->mIsDone = true;
                } );
            }

            return false;
        }

        const std::lock_guard lock{ job.mCooking->mMutex };

        if ( !job.mCooking->mIsDone ) {
            return false;
        }

        if ( job.mCooking->mError.empty() ) {
            finished.push_back( job.mSubject.mPath );
        }
        else {
            mError = job.mCooking->mError;
            MKT_CORE_LOGGER_ERROR( "Impostor of {}: {}", job.mSubject.mPath.GetC_Str(), mError.c_str() );
        }

        return true;
    }

    auto ImpostorBaker::Update() -> eastl::vector<filesystem::Path> {
        MKT_BEGIN_PROFILER();
        eastl::vector<filesystem::Path> finished{};

        if ( mJobs.empty() ) {
            return finished;
        }

        bool isOver{};

        try {
            isOver = Advance( *mJobs.front(), finished );
        } catch ( const std::exception &exception ) {
            mError = exception.what();
            MKT_CORE_LOGGER_ERROR( "Impostor of {}: {}", mJobs.front()->mSubject.mPath.GetC_Str(), mError.c_str() );
            isOver = true;
        }

        if ( isOver ) {
            mJobs.erase( mJobs.begin() );
        }

        return finished;
    }

    auto ImpostorBaker::Cancel( const filesystem::Path &directory ) -> void {
        const eastl::string_view folder{ directory.GetC_Str() };

        // The first may be on the graphics card; it finishes.
        for ( usize index{ mJobs.size() }; index-- > 1; ) {
            if ( eastl::string_view{ mJobs[index]->mSubject.mPath.GetC_Str() }.starts_with( folder ) ) {
                mJobs.erase( mJobs.begin() + index );
            }
        }
    }

    auto ImpostorBaker::IsIdle() const -> bool {
        return mJobs.empty();
    }

    auto ImpostorBaker::IsBaking( const filesystem::Path &path ) const -> bool {
        return eastl::any_of( mJobs.begin(), mJobs.end(), [&]( const auto &job ) {
            return job->mSubject.mPath == path;
        } );
    }

    auto ImpostorBaker::GetError() const -> const eastl::string & {
        return mError;
    }

    // The owner has waited for the device: a graph that is still in flight must not go.
    auto ImpostorBaker::Shutdown() -> void {
        mJobs.clear();
    }
}
