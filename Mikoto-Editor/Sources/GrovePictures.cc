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


#include <filesystem>

#include <Core/Profiler.hh>

#include <Application/GrovePictures.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scene/WorldPartition.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // More pictures of fewer texels: see kPictureResolution for how large it ever looks.
    static constexpr u32 kPicturesAcross{ 8 };

    // Every mesh of the grove as one model around the grove's origin; empty if it has none.
    static auto MakeSubject( const scene::World &world, const scene::FarGrove &grove ) -> graphics::ImpostorSubject {
        graphics::ImpostorSubject subject{};
        asset::ModelCreateDescription description{};
        const auto toGrove{ glm::translate( float4x4{ 1.0f }, float3{ world.GetOrigin() - grove.mOrigin } ) };

        const auto add{ [&]( const scene::Actor &actor ) {
            const auto *mesh{ world.GetRegistry().try_get<scene::MeshComponent>( actor.Get() ) };
            const auto *node{ mesh && !mesh->IsShadowOnly() && !mesh->IsDecalMesh() && !mesh->IsSkinned() ? mesh->GetMesh() : nullptr };

            if ( !node || !node->HasGeometry() ) {
                return;
            }

            const auto *slot{ world.GetRegistry().try_get<scene::MaterialComponent>( actor.Get() ) };
            auto material{ slot && slot->HasMaterial() ? slot->GetMaterial() : material::MaterialHandle{} };
            auto *surface{ dynamic_cast<material::SurfaceMaterial *>( material.GetPtr() ) };

            description.AddMesh( as<u32>( subject.mMaterials.size() ), asset::MeshCreateDescription{
                .mRenderData = node->GetRenderData(),
                .mTransform = toGrove * actor.GetComponent<scene::TransformComponent>().GetWorldTransform(),
                .mProperties = node->GetProperties(),
            } );
            subject.mMaterials.push_back( surface ? core::Ref<material::SurfaceMaterial>{ surface } : core::Ref<material::SurfaceMaterial>{} );
        } };

        auto pending{ grove.mRoots };

        while ( !pending.empty() ) {
            const auto *actor{ world.FindByID( pending.back() ) };
            pending.pop_back();

            if ( actor ) {
                add( *actor );

                for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
                    pending.push_back( child );
                }
            }
        }

        if ( !subject.mMaterials.empty() ) {
            subject.mModel = asset::ModelHandle::New( eastl::move( description ) );
        }

        return subject;
    }

    auto GrovePictures::Start( const scene::World &world, const filesystem::Path &directory ) -> void {
        std::error_code error{};
        std::filesystem::create_directories( directory.GetPathTyped<std::filesystem::path>(), error );

        mWorld = MKT_ADDRESSOF( world );
        mDirectory = directory;
        mGroves = scene::WorldPartition::CollectFarGroves( world ).mGroves;
        mNext = 0;
    }

    auto GrovePictures::Cancel() -> void {
        mGroves.clear();
        mNext = 0;
    }

    auto GrovePictures::Update( const scene::World *world, graphics::ImpostorBaker &baker ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !IsRunning() ) {
            return;
        }

        if ( world != mWorld ) {
            Cancel();
            return;
        }

        while ( baker.IsIdle() && IsRunning() ) {
            const auto &grove{ mGroves[mNext++] };
            auto subject{ MakeSubject( *world, grove ) };

            if ( subject.mModel ) {
                subject.mPath = scene::FarGroves::GetPicturePath( mDirectory, grove );
                baker.Bake( eastl::move( subject ), asset::ImpostorDescription{
                    .mGrid = kPicturesAcross,
                    .mViewResolution = scene::FarGroves::kPictureResolution,
                } );
            }
        }
    }

    auto GrovePictures::IsRunning() const -> bool {
        return mNext < mGroves.size();
    }

    auto GrovePictures::GetCount() const -> usize {
        return mGroves.size();
    }

    auto GrovePictures::GetDone() const -> usize {
        return mNext;
    }
}
