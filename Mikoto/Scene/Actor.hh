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

#ifndef MIKOTO_SCENE_ACTOR_HH
#define MIKOTO_SCENE_ACTOR_HH

#include <EASTL/utility.h>
#include <EASTL/string_view.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Memory/Allocator.hh>

namespace mikoto::scene {

    /** What an actor was made as. */
    enum class ActorType {
        eEmpty,
        eSound,
        eMaterial,
        eLight,
        eText,
        eMesh,
        eCamera,
        eCanvas,
        eGrouping,
        eScript,
        eWater,
        eTerrain,
        eCount,
    };

    /** A handle to something in a world. It is as cheap to copy as a pointer, and becomes invalid when the actor is destroyed. */
    class Actor {
    public:
        /**
         * Returns true if this entity is the same as other, meaning they have the
         * same handle and are part of the same scene
         * @param other entity to compare the implicit parameter to
         * */
        auto operator==(const Actor& other) const -> bool;

        /**
         * Sets the specific entity classification type
         * @param type the new ActorType enum value to assign to this entity
         * */
        auto SetType( ActorType type ) -> void;

        /**
         * Returns the component with specified type
         * @returns specified component
         * @tparam ComponentType type of the component to be looked for
         * */
        template<typename ComponentType>
        auto GetComponent() -> ComponentType& {
            return mRegistry->get<ComponentType>(mHandle);
        }

        /**
         * Returns the component with specified type
         * @returns specified component
         * @tparam ComponentType type of the component to be looked for
         * */
        template<typename ComponentType>
        auto GetComponent() const -> const ComponentType& {
            return mRegistry->get<ComponentType>(mHandle);
        }

        /**
         * Returns the list of components specified as a tuple
         * @returns list of specified components
         * */
        template<typename... ComponentTypeList>
        auto GetComponentList() -> decltype(auto) {
            return std::forward_as_tuple(mRegistry->get<ComponentTypeList...>(mHandle));
        }

        /**
         * Adds the specified components to this entity
         * @returns The newly added component
         * @param args pack containing the arguments to initialize the new component
         * @tparam ComponentType type of the new component
         * @tparam Args pack of types for the arguments required to initialize the new component
         * */
        template<typename ComponentType, typename... Args>
        auto AddComponent(Args&&... args) -> ComponentType& {
            MKT_BEGIN_PROFILER();
            ComponentType& newComponent{ mRegistry->emplace_or_replace<ComponentType>(mHandle, eastl::forward<Args>(args)...) };

            return newComponent;
        }

        /**
         * Adds the specified components to this entity, or returns the instance if any.
         * @returns The newly added component or existing one
         * @param args pack containing the arguments to initialize the new component
         * @tparam ComponentType type of the new component
         * @tparam Args pack of types for the arguments required to initialize the new component
         * */
        template<typename ComponentType, typename... Args>
        auto GetOrEmplace(Args&&... args) -> ComponentType& {
            MKT_BEGIN_PROFILER();
            ComponentType& newComponent{ mRegistry->get_or_emplace<ComponentType>(mHandle, eastl::forward<Args>(args)...) };

            return newComponent;
        }

        /**
         * Removes the component if and only if it is part of this entity
         * @tparam ComponentType type of the component to be added
         * */
        template<typename ComponentType>
        auto RemoveComponent() -> void {
            MKT_BEGIN_PROFILER();
            if ( !HasComponent<ComponentType>()) {
                return;
            }

            mRegistry->remove<ComponentType>(mHandle);
        }

        /**
         * Retrieves the current classification type of the entity
         * @returns the active ActorType configuration enum of this entity
         * */
        MKT_NODISCARD auto GetType() const -> ActorType;

        /**
         * Provides access to the underlying registry handle managing this entity
         * @returns a reference or copy of the internal registry handle object
         * */
        MKT_NODISCARD auto Get() const -> const entt::entity&;

        /**
         * Returns true if this entity contains all the components listed in the parameter pack
         * @returns true if this entity contains all components of the parameter pack list
         * @tparam ComponentTypeList parameter pack containing all the components to be checked
         * */
        template<typename... ComponentTypeList>
        MKT_NODISCARD auto HasAllComponents() const -> bool {
            return mRegistry->all_of<ComponentTypeList...>(mHandle);
        }

        /**
         * Returns true if this entity contains at least one of the components listed in the parameter pack
         * @returns true if this entity contains at least one of the components of the parameter pack list
         * @tparam ComponentTypeList parameter pack containing all the components to be checked
         * */
        template<typename... ComponentTypeList>
        MKT_NODISCARD auto HasAnyOfComponents() const -> bool {
            return mRegistry->any_of<ComponentTypeList...>(mHandle);
        }

        /**
         * Returns true if this entity contains the given component
         * @returns true if this entity contains the given component
         * @tparam ComponentType component to be checked
         * */
        template<typename ComponentType>
        MKT_NODISCARD auto HasComponent() const -> bool {
            return HasAllComponents<ComponentType>();
        }

        /**
         * Returns true if this entity is valid, false otherwise
         * @returns true if the implicit parameter is a valid entity
         * */
        MKT_NODISCARD auto IsValid() const -> bool;

        /**
         * Returns a string view representation of the current entity type
         * @returns an eastl::string_view containing the name of the entity type
         * */
        MKT_NODISCARD static constexpr auto GetTypeString( ActorType type ) -> eastl::string_view {
            switch ( type ) {
                case ActorType::eEmpty: return "Empty";
                case ActorType::eSound: return "Sound";
                case ActorType::eMaterial: return "Material";
                case ActorType::eLight: return "Light";
                case ActorType::eText: return "Text";
                case ActorType::eMesh: return "Mesh";
                case ActorType::eCamera: return "Camera";
                case ActorType::eCanvas: return "Canvas";
                case ActorType::eGrouping: return "Group";
                case ActorType::eScript: return "Script";
                case ActorType::eWater: return "Water";
                case ActorType::eTerrain: return "Terrain";
                default: return "Unknown";
            }
        }

        ~Actor();

    private:
        friend class World;

    private:
        // [Internal usage]
        explicit Actor(entt::registry& registry, ActorType type );

        /**
         * Puts this entity into an invalid state. Other methods are not recommended to be called
         * on the implicit parameter after a call to this function, otherwise it may result
         * in undefined behavior. This entity can be validated again via move or copy assigment
         * */
        auto Invalidate() -> void;

    private:
        entt::entity mHandle{ entt::null };
        entt::registry* mRegistry{ nullptr };

        ActorType mType{ ActorType::eEmpty };
    };
}

#endif// MIKOTO_SCENE_ACTOR_HH
