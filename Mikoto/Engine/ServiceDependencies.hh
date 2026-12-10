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

#ifndef MIKOTO_ENGINE_SERVICE_DEPENDENCIES_HH
#define MIKOTO_ENGINE_SERVICE_DEPENDENCIES_HH

#include <concepts>
#include <typeindex>
#include <type_traits>

#include <EASTL/vector.h>

#include <Core/Service.hh>

namespace mikoto::animation {
    class AnimationSystem;
}

namespace mikoto::asset {
    class AssetRegistryService;
}

namespace mikoto::audio {
    class AudioService;
}

namespace mikoto::core {
    class LocalizationService;
    class SystemStats;
}

namespace mikoto::filesystem {
    class FileService;
    class FileWatcherService;
}

namespace mikoto::physics {
    class PhysicSystem;
}

namespace mikoto::platform {
    class EventSystem;
    class InputSystem;
}

namespace mikoto::renderer {
    class RenderSystem;
}

namespace mikoto::scene {
    class SceneManager;
}

namespace mikoto::scripting {
    class ScriptingService;
}

namespace mikoto::threading {
    class TaskService;
}

namespace mikoto::video {
    class VideoService;
}

namespace mikoto::engine {

    template<typename Type>
    concept ServiceType = std::derived_from<Type, core::IService> && !std::is_abstract_v<Type>;

    // Types, not instances: constructing this list never constructs a service.
    // Resolution happens once when registering services, never per frame.
    template<typename... Dependencies>
    struct ServiceList {
        template<ServiceType Owner, bool Execution = false>
        static auto Resolve() -> eastl::vector<std::type_index> {
            static_assert( ( ServiceType<Dependencies> && ... ), "Dependencies must be concrete services" );
            static_assert( ( !std::same_as<Owner, Dependencies> && ... ), "A service cannot depend on itself" );

            if constexpr ( Execution ) {
                static_assert( ( std::derived_from<Dependencies, core::ISubsystem> && ... ), "UpdateAfter must name subsystems with Update()" );
            }

            return { std::type_index{ typeid( Dependencies ) }... };
        }
    };

    // Initialization describes lifetime: prerequisites initialize first and
    // remain alive until this service shuts down. UpdateAfter only orders ticks;
    // it does not implicitly add a lifetime edge or make shared data thread-safe.
    template<typename InitializationDependencies = ServiceList<>, typename UpdateDependencies = ServiceList<>>
    struct ServiceDependencySet {
        using Initialization = InitializationDependencies;
        using UpdateAfter = UpdateDependencies;
    };

    template<typename Type>
    struct ServiceDependencies : ServiceDependencySet<> {
    };


    // Engine owns the built-in lifetime and tick graph. Service headers stay
    // independent of orchestration and feature-module selection.

#if MIKOTO_MODULE_ANIMATION
    template<>
    struct ServiceDependencies<animation::AnimationSystem>
        : ServiceDependencySet<ServiceList<threading::TaskService>,
#if MIKOTO_MODULE_RENDERER
        ServiceList<platform::InputSystem>
#else
        ServiceList<>
#endif
        > {
    };
#endif

    template<>
    struct ServiceDependencies<core::LocalizationService>
        : ServiceDependencySet<ServiceList<filesystem::FileService>
        > {
    };

    template<>
    struct ServiceDependencies<core::SystemStats>
        : ServiceDependencySet<ServiceList<>,
#if MIKOTO_MODULE_RENDERER
        ServiceList<platform::InputSystem>
#else
        ServiceList<>
#endif
        > {
    };

#if MIKOTO_MODULE_ASSETS
    template<>
    struct ServiceDependencies<asset::AssetRegistryService>
        : ServiceDependencySet<ServiceList<renderer::RenderSystem, filesystem::FileService, filesystem::FileWatcherService, threading::TaskService, audio::AudioService>
        > {
    };
#endif

#if MIKOTO_MODULE_PHYSICS
    // Physics debug resources require the device; ragdoll shutdown releases animator bindings.
    template<>
    struct ServiceDependencies<physics::PhysicSystem>
        : ServiceDependencySet<ServiceList<renderer::RenderSystem, asset::AssetRegistryService
#if MIKOTO_MODULE_ANIMATION
                    , animation::AnimationSystem
#endif
                    >,
#if MIKOTO_MODULE_ANIMATION
        ServiceList<animation::AnimationSystem>
#else

#if MIKOTO_MODULE_RENDERER
        ServiceList<platform::InputSystem>
#else
        ServiceList<>
#endif
#endif
        > {
    };
#endif

#if MIKOTO_MODULE_RENDERER
    template<>
    struct ServiceDependencies<platform::InputSystem>
        : ServiceDependencySet<ServiceList<platform::EventSystem>> {
    };
#endif

#if MIKOTO_MODULE_RENDERER
    template<>
    struct ServiceDependencies<renderer::RenderSystem>
        : ServiceDependencySet<ServiceList<filesystem::FileService, platform::EventSystem, platform::InputSystem>, ServiceList<platform::InputSystem, animation::AnimationSystem, physics::PhysicSystem, scripting::ScriptingService, core::SystemStats>
        > {
    };
#endif

#if MIKOTO_MODULE_SCENE
    // Worlds release asset, physics, animator, audio and script handles before their owners shut down.
    template<>
    struct ServiceDependencies<scene::SceneManager>
        : ServiceDependencySet<ServiceList<asset::AssetRegistryService, audio::AudioService, physics::PhysicSystem,
                    animation::AnimationSystem, scripting::ScriptingService
#if MIKOTO_MODULE_VIDEO
                    , video::VideoService
#endif
                    >
        > {
    };
#endif

#if MIKOTO_MODULE_SCRIPTING
    // Scripts consume contacts after physics jobs and pose synchronization complete.
    template<>
    struct ServiceDependencies<scripting::ScriptingService>
        : ServiceDependencySet<ServiceList<filesystem::FileService, filesystem::FileWatcherService>,
#if MIKOTO_MODULE_PHYSICS
        ServiceList<physics::PhysicSystem>
#else

#if MIKOTO_MODULE_RENDERER
        ServiceList<platform::InputSystem>
#else
        ServiceList<>
#endif
#endif
        > {
    };
#endif

#if MIKOTO_MODULE_VIDEO
    template<>
    struct ServiceDependencies<video::VideoService>
        : ServiceDependencySet<ServiceList<asset::AssetRegistryService, audio::AudioService, threading::TaskService>
        > {
    };
#endif

}// namespace mikoto::engine

#endif// MIKOTO_ENGINE_SERVICE_DEPENDENCIES_HH
