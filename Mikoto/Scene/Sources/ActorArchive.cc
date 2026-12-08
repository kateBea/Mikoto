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

#include <string_view>

#include <ankerl/unordered_dense.h>

#include <Core/Exception.hh>
#include <Scene/ActorArchive.hh>

namespace mikoto::scene {

    auto ActorArchive::RebuildMetadata() -> void {
        const auto objects{ mDocument["Objects"] };

        if ( !mDocument.IsMap() || mDocument["Version"].as<int>( 0 ) != 5 ||
             !objects.IsSequence() || objects.size() == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Prefab requires a version-5 actor archive." );
        }

        ankerl::unordered_dense::map<core::u64, YAML::Node> actors{};
        ankerl::unordered_dense::set<core::u64> animators{};
        ankerl::unordered_dense::map<core::u64, eastl::vector<core::u64>> children{};
        const auto gather = [&]( auto &&self, const YAML::Node &actor, core::u64 parent, core::u32 depth ) -> void {
            constexpr core::u32 kMaximumHierarchyDepth{ 128 };
            constexpr core::usize kMaximumActors{ 1000000 };

            if ( depth > kMaximumHierarchyDepth || actors.size() >= kMaximumActors || !actor.IsMap() ) {
                MKT_THROW_RUNTIME_ERROR( "Prefab hierarchy exceeds the supported bounds." );
            }

            const auto id{ actor["ID"].as<core::u64>() };

            if ( id == 0 || !actors.try_emplace( id, actor ).second ) {
                MKT_THROW_RUNTIME_ERROR( "Prefab actor IDs must be unique and nonzero." );
            }

            if ( actor["PrefabInstanceComponent"] ) {
                MKT_THROW_RUNTIME_ERROR( "Nested prefab links are not supported yet. Unpack the nested instance first." );
            }

            if ( parent ) {
                children[parent].push_back( id );
            }

            if ( const auto animator{ actor["AnimatorComponent"] } ) {
                if ( !animators.insert( animator["ID"].as<core::u64>() ).second ) {
                    MKT_THROW_RUNTIME_ERROR( "Prefab animator IDs must be unique." );
                }
            }

            if ( const auto descendants{ actor["Children"] } ) {
                if ( !descendants.IsSequence() ) {
                    MKT_THROW_RUNTIME_ERROR( "Prefab children must be a sequence." );
                }

                for ( const auto &child: descendants ) {
                    self( self, child, id, depth + 1 );
                }
            }
        };

        for ( const auto &actor: objects ) {
            gather( gather, actor, 0, 0 );
        }

        const auto requireActor = [&]( core::u64 id ) -> void {
            if ( id && !actors.contains( id ) ) {
                MKT_THROW_RUNTIME_ERROR( "Prefab references an actor outside its hierarchy." );
            }
        };

        // The same EntityID keys are retained in files for compatibility with worlds.
        // Animator IDs have a separate remapping domain; material/asset IDs stay shared.
        const auto references = [&]( auto &&self, const YAML::Node &node, core::u32 depth ) -> void {
            if ( depth > 256 ) {
                MKT_THROW_RUNTIME_ERROR( "Prefab component data is too deeply nested." );
            }

            if ( node.IsMap() ) {
                for ( const auto &entry: node ) {
                    const auto key{ entry.first.as<std::string>() };
                    const std::string_view name{ key };

                    if ( name.ends_with( "EntityID" ) || name.ends_with( "ActorID" ) ) {
                        requireActor( entry.second.as<core::u64>() );
                    }
                    else if ( name == "ColliderEntities" ) {
                        for ( const auto &id: entry.second ) {
                            requireActor( id.as<core::u64>() );
                        }
                    }
                    else if ( name != "Children" ) {
                        self( self, entry.second, depth + 1 );
                    }
                }
            }
            else if ( node.IsSequence() ) {
                for ( const auto &entry: node ) {
                    self( self, entry, depth + 1 );
                }
            }
        };

        for ( const auto &[id, actor]: actors ) {
            references( references, actor, 0 );

            if ( const auto group{ actor["GroupComponent"] } ) {
                for ( const auto &member: group["Members"] ) {
                    const auto child{ member.as<core::u64>() };
                    requireActor( child );
                    children[id].push_back( child );
                }
            }

            if ( const auto skin{ actor["SkinnedMeshRenderer"] } ) {
                if ( !animators.contains( skin["AnimatorID"].as<core::u64>() ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Prefab skin references an external animator." );
                }
            }

            for ( const auto component: { "AudioSourceComponent", "AudioMixerGroupComponent" } ) {
                if ( const auto audio{ actor[component] } ) {
                    requireActor( audio["Output"].as<core::u64>( 0 ) );
                    requireActor( audio["Mixer"].as<core::u64>( 0 ) );
                }
            }
        }

        const auto root{ mDocument["PrefabRoot"].as<core::u64>( objects[0]["ID"].as<core::u64>() ) };

        if ( root == 0 || !actors.contains( root ) ) {
            MKT_THROW_RUNTIME_ERROR( "Prefab root must identify an archived actor." );
        }

        // Transform parenting and organizational membership can reach an actor
        // through two paths. Detect cycles without rejecting that valid overlap.
        ankerl::unordered_dense::map<core::u64, core::usize> dependencies{};

        for ( const auto &[id, actor]: actors ) {
            dependencies.try_emplace( id, 0 );
        }

        for ( const auto &[id, descendants]: children ) {
            for ( const auto child: descendants ) {
                ++dependencies.at( child );
            }
        }

        eastl::vector<core::u64> ready{};

        for ( const auto &[id, count]: dependencies ) {
            if ( count == 0 ) {
                ready.push_back( id );
            }
        }

        core::usize visited{};

        while ( !ready.empty() ) {
            const auto id{ ready.back() };
            ready.pop_back();
            ++visited;

            if ( const auto found{ children.find( id ) }; found != children.end() ) {
                for ( const auto child: found->second ) {
                    if ( --dependencies.at( child ) == 0 ) {
                        ready.push_back( child );
                    }
                }
            }
        }

        if ( visited != actors.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Prefab contains a cyclic hierarchy." );
        }

        ankerl::unordered_dense::set<core::u64> reached{};
        eastl::vector<core::u64> pending{ root };

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();

            if ( !reached.insert( id ).second ) {
                continue;
            }

            if ( const auto found{ children.find( id ) }; found != children.end() ) {
                pending.insert( pending.end(), found->second.begin(), found->second.end() );
            }
        }

        if ( reached.size() != actors.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Prefab must contain one connected root hierarchy." );
        }

        mRootActorID = root;
        mActorCount = actors.size();
    }

}// namespace mikoto::scene
