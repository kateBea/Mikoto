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
#include <string>

#include <ankerl/unordered_dense.h>
#include <nlohmann/json.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Material/Graph/MaterialGraphState.hh>
#include <Material/Graph/MaterialParameterCollection.hh>
#include <Material/SurfaceMaterial.hh>
#include <Particles/ParticleEffect.hh>
#include <Particles/ParticleSimulatorComponent.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Api/AnimatableProperties.hh>
#include <Scripting/Api/OwnSurface.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>

namespace mikoto::scripting::api {

    using namespace mikoto::core;

    // ---------------------------------------------------------------- What values are

    /** What stands after the dot in the name of a value the user has named. */
    struct NamedKind {
        eastl::string_view mName{};
        AnimatableKind mKind{};
        u32 mChannels{ 1 };
    };

    static constexpr NamedKind kNamedKinds[]{
        { "Number", AnimatableKind::eNumber },
        { "Whole", AnimatableKind::eWhole },
        { "Switch", AnimatableKind::eSwitch },
        { "Vector2", AnimatableKind::eVector, 2 },
        { "Vector3", AnimatableKind::eVector, 3 },
        { "Vector4", AnimatableKind::eVector, 4 },
        { "Color", AnimatableKind::eColor, 4 },
    };

    static auto FindNamedKind( const eastl::string_view name ) -> const NamedKind * {
        const auto found{ eastl::find_if( eastl::begin( kNamedKinds ), eastl::end( kNamedKinds ), [name]( const NamedKind &kind ) { return kind.mName == name; } ) };
        return found != eastl::end( kNamedKinds ) ? found : nullptr;
    }

    static auto IsKind( const AnimatableProperty &property, const eastl::string_view name ) -> bool {
        const auto *kind{ FindNamedKind( name ) };
        return kind && kind->mKind == property.mKind && kind->mChannels == property.mChannels;
    }

    // ---------------------------------------------------------------- User parameters of particles

    static auto GetKindName( const particles::ParticleParameterKind kind ) -> eastl::string_view {
        switch ( kind ) {
            case particles::ParticleParameterKind::eFloat: return "Number";
            case particles::ParticleParameterKind::eInteger: return "Whole";
            case particles::ParticleParameterKind::eBool: return "Switch";
            case particles::ParticleParameterKind::eFloat3: return "Vector3";
            case particles::ParticleParameterKind::eColor: return "Color";
            default: return {};
        }
    }

    static auto FindParticleParameter( const AnimatableProperty &property, const scene::Actor &actor ) -> const particles::ParticleUserParameter * {
        if ( !actor.HasComponent<particles::ParticleSimulatorComponent>() ) {
            return nullptr;
        }

        const auto &effect{ actor.GetComponent<particles::ParticleSimulatorComponent>().GetEffect() };
        const auto *parameter{ effect ? effect->FindParameter( property.mProperty ) : nullptr };
        return parameter && IsKind( property, GetKindName( parameter->mKind ) ) ? parameter : nullptr;
    }

    static auto HasParticleParameter( const AnimatableProperty &property, scene::Actor &actor ) -> bool {
        return FindParticleParameter( property, actor ) != nullptr;
    }

    static auto ReadParticleParameter( const AnimatableProperty &property, scene::Actor &actor ) -> float4 {
        return actor.GetComponent<particles::ParticleSimulatorComponent>().GetParameter( property.mProperty ).value_or( float4{} );
    }

    static auto WriteParticleParameter( const AnimatableProperty &property, scene::Actor &actor, const float4 &value ) -> void {
        auto &simulator{ actor.GetComponent<particles::ParticleSimulatorComponent>() };

        // The effect's own value needs none of the actor's.
        if ( value == FindParticleParameter( property, actor )->mDefault ) {
            simulator.ResetParameter( property.mProperty );
        }
        else {
            ( void )simulator.SetParameter( property.mProperty, value );
        }
    }

    // ---------------------------------------------------------------- Parameters of material graphs

    static auto GetKindName( const material::graph::ValueType type ) -> eastl::string_view {
        switch ( type ) {
            case material::graph::ValueType::eFloat: return "Number";
            case material::graph::ValueType::eInt: return "Whole";
            case material::graph::ValueType::eBool: return "Switch";
            case material::graph::ValueType::eFloat2: return "Vector2";
            case material::graph::ValueType::eFloat3: return "Vector3";
            case material::graph::ValueType::eFloat4: return "Vector4";
            case material::graph::ValueType::eColor: return "Color";
            default: return {};
        }
    }

    static auto ToValue( const material::graph::ValueType type, const float4 &value ) -> material::graph::Value {
        using material::graph::Value;
        using material::graph::ValueType;

        switch ( type ) {
            case ValueType::eInt: return Value::Int( FromChannels<i32>( value ) );
            case ValueType::eBool: return Value::Bool( FromChannels<bool>( value ) );
            case ValueType::eFloat2: return Value::Vector( 2, value );
            case ValueType::eFloat3: return Value::Vector( 3, value );
            case ValueType::eFloat4: return Value::Vector( 4, value );
            case ValueType::eColor: return Value::Color( value );
            default: return Value::Float( value.x );
        }
    }

    static auto FindSurface( const scene::Actor &actor ) -> core::Ref<material::SurfaceMaterial> {
        return actor.HasComponent<scene::MaterialComponent>() ? actor.GetComponent<scene::MaterialComponent>().GetMaterial().As<material::SurfaceMaterial>() : nullptr;
    }

    static auto FindMaterialParameter( const AnimatableProperty &property, const material::SurfaceMaterial &surface ) -> const material::graph::IRParameter * {
        const auto &parameters{ surface.GetGraph()->GetParameters() };
        const auto found{ eastl::find_if( parameters.begin(), parameters.end(), [&property]( const material::graph::IRParameter &parameter ) {
            return parameter.mName == property.mProperty && parameter.mCollection == property.mOwner && IsKind( property, GetKindName( parameter.mDefault.mType ) );
        } ) };
        return found != parameters.end() ? found : nullptr;
    }

    static auto HasMaterialParameter( const AnimatableProperty &property, scene::Actor &actor ) -> bool {
        const auto surface{ FindSurface( actor ) };
        return surface && FindMaterialParameter( property, *surface );
    }

    static auto ReadMaterialParameter( const AnimatableProperty &property, scene::Actor &actor ) -> float4 {
        const auto surface{ FindSurface( actor ) };
        const auto value{ surface->GetGraph()->GetParameterValue( property.mProperty ) };
        return value ? value->AsFloat4() : FindMaterialParameter( property, *surface )->mDefault.AsFloat4();
    }

    static auto WriteMaterialParameter( const AnimatableProperty &property, scene::Actor &actor, const float4 &value ) -> void {
        if ( ReadMaterialParameter( property, actor ) == value ) {
            return;
        }

        auto &surface{ TakeOwnSurface( actor ) };

        if ( const auto *parameter{ FindMaterialParameter( property, surface ) } ) {
            ( void )surface.GetGraph()->SetParameterValue( property.mProperty, ToValue( parameter->mDefault.mType, value ) );
        }
    }

    static auto ReadCollectionEntry( const AnimatableProperty &property, scene::Actor & ) -> float4 {
        const auto value{ material::graph::GetCollectionValue( property.mOwner, property.mProperty ) };
        return value ? value->AsFloat4() : float4{};
    }

    static auto WriteCollectionEntry( const AnimatableProperty &property, scene::Actor &actor, const float4 &value ) -> void {
        // Each change has every material that reads it encoded again.
        if ( ReadCollectionEntry( property, actor ) == value ) {
            return;
        }

        const auto *collection{ material::graph::ResolveCollection( property.mOwner ) };
        const auto *entry{ collection ? collection->Find( property.mProperty ) : nullptr };

        if ( entry && entry->mValue.AsFloat4() == value ) {
            material::graph::ResetCollectionValue( property.mOwner, property.mProperty );
        }
        else {
            ( void )material::graph::SetCollectionFloats( property.mOwner, property.mProperty, value );
        }
    }

    // ---------------------------------------------------------------- Fields of scripts

    static auto GetKindName( const BehaviourField &field ) -> eastl::string_view {
        if ( field.mList ) {
            return {};
        }

        switch ( field.mType ) {
            case BehaviourFieldType::eFloat: return "Number";
            case BehaviourFieldType::eInt: return "Whole";
            case BehaviourFieldType::eBool: return "Switch";
            case BehaviourFieldType::eVector2: return "Vector2";
            case BehaviourFieldType::eVector3: return "Vector3";
            case BehaviourFieldType::eVector4: return "Vector4";
            case BehaviourFieldType::eColor: return "Color";
            default: return {};
        }
    }

    static auto FindSlot( const AnimatableProperty &property, const scene::Actor &actor ) -> const scene::BehaviourSlot * {
        if ( !actor.HasComponent<scene::BehaviourComponent>() ) {
            return nullptr;
        }

        const auto slots{ actor.GetComponent<scene::BehaviourComponent>().GetSlots() };
        const auto found{ eastl::find_if( slots.begin(), slots.end(), [&property]( const scene::BehaviourSlot &slot ) { return GetBehaviourClassName( slot ) == property.mOwner; } ) };
        return found != slots.end() ? &*found : nullptr;
    }

    /** The class's own value of the field, as JSON; discarded without such a field. */
    static auto GetFieldDefault( const AnimatableProperty &property, const scene::BehaviourSlot &slot ) -> nlohmann::json {
        const auto schema{ BehaviourRuntimes::FindSchema( slot.mLanguage, slot.mSource, slot.mClassName ) };
        const auto *field{ schema ? schema->FindField( property.mProperty ) : nullptr };
        return nlohmann::json::parse( field && IsKind( property, GetKindName( *field ) ) ? field->mDefault.c_str() : "", nullptr, false );
    }

    static auto ReadField( const AnimatableProperty &property, const scene::Actor &actor ) -> nlohmann::json {
        const auto *slot{ FindSlot( property, actor ) };
        const auto *system{ slot ? BehaviourWorldSystem::Find( ScriptContext::RequireCurrent() ) : nullptr };

        if ( !slot ) {
            return nlohmann::json{ nlohmann::json::value_t::discarded };
        }

        const auto text{ system ? const_cast<BehaviourWorldSystem *>( system )->ReadFields( ScriptContext::GetActorId( actor ), *slot ) : slot->mFields };
        const auto fields{ nlohmann::json::parse( text.c_str(), nullptr, false ) };
        const auto found{ fields.is_object() ? fields.find( property.mProperty ) : fields.end() };
        return fields.is_object() && found != fields.end() ? *found : GetFieldDefault( property, *slot );
    }

    /** Nothing where the field holds something else. */
    static auto ToChannels( const AnimatableProperty &property, const nlohmann::json &field ) -> eastl::optional<float4> {
        if ( field.is_boolean() ) {
            return property.mKind == AnimatableKind::eSwitch ? eastl::optional{ ToChannels( field.get<bool>() ) } : eastl::nullopt;
        }

        if ( field.is_number() ) {
            return property.mChannels == 1 ? eastl::optional{ ToChannels( field.get<f32>() ) } : eastl::nullopt;
        }

        if ( !field.is_array() || field.size() != property.mChannels ) {
            return eastl::nullopt;
        }

        float4 value{};

        for ( u32 channel{}; channel < property.mChannels; ++channel ) {
            if ( !field[channel].is_number() ) {
                return eastl::nullopt;
            }

            value[static_cast<glm::length_t>( channel )] = field[channel].get<f32>();
        }

        return value;
    }

    static auto ToField( const AnimatableProperty &property, const float4 &value ) -> nlohmann::json {
        switch ( property.mKind ) {
            case AnimatableKind::eSwitch: return FromChannels<bool>( value );
            case AnimatableKind::eWhole: return FromChannels<i32>( value );
            case AnimatableKind::eNumber: return value.x;
            default: break;
        }

        auto field( nlohmann::json::array() );

        for ( u32 channel{}; channel < property.mChannels; ++channel ) {
            field.push_back( value[static_cast<glm::length_t>( channel )] );
        }

        return field;
    }

    static auto HasField( const AnimatableProperty &property, scene::Actor &actor ) -> bool {
        return ToChannels( property, ReadField( property, actor ) ).has_value();
    }

    static auto ReadFieldValue( const AnimatableProperty &property, scene::Actor &actor ) -> float4 {
        return ToChannels( property, ReadField( property, actor ) ).value_or( float4{} );
    }

    static auto WriteFieldValue( const AnimatableProperty &property, scene::Actor &actor, const float4 &value ) -> void {
        const auto *slot{ FindSlot( property, actor ) };

        if ( !slot ) {
            return;
        }

        auto &world{ ScriptContext::RequireCurrent() };
        const auto id{ slot->mId };
        nlohmann::json written( nlohmann::json::object() );
        written[property.mProperty] = ToField( property, value );

        // In the editor the saved field moves along; a game changes only the running script.
        if ( !world.IsPlaying() ) {
            auto saved( nlohmann::json::parse( slot->mFields.c_str(), nullptr, false ) );

            if ( !saved.is_object() ) {
                saved = nlohmann::json::object();
            }

            if ( ToChannels( property, GetFieldDefault( property, *slot ) ) == eastl::optional{ value } ) {
                saved.erase( property.mProperty );
            }
            else {
                saved[property.mProperty] = written[property.mProperty];
            }

            ( void )actor.GetComponent<scene::BehaviourComponent>().SetFields( id, saved.dump().c_str() );
        }

        if ( auto *system{ BehaviourWorldSystem::Find( world ) } ) {
            system->WriteFields( ScriptContext::GetActorId( actor ), id, written.dump().c_str() );
        }
    }

    // ---------------------------------------------------------------- Names

    /** A property and the texts it points to. */
    struct NamedProperty {
        eastl::string mName{};
        eastl::string mComponent{};
        eastl::string mOwner{};
        eastl::string mEntry{};
        AnimatableProperty mProperty{};
    };

    static constexpr eastl::string_view kParticles{ "ParticleSystem" };
    static constexpr eastl::string_view kMaterial{ "Renderer" };
    static constexpr eastl::string_view kCollection{ "MaterialParameters" };
    static constexpr eastl::string_view kScript{ "Behaviour" };

    static auto MakeName( const eastl::string_view component, const eastl::string_view owner, const eastl::string_view entry, const eastl::string_view kind ) -> eastl::string {
        eastl::string name{ component };
        name += '[';
        name.append( owner.data(), owner.size() );

        if ( !owner.empty() ) {
            name += '/';
        }

        name.append( entry.data(), entry.size() );
        name += "].";
        name.append( kind.data(), kind.size() );
        return name;
    }

    static auto MakeNamedProperty( const eastl::string_view name ) -> eastl::unique_ptr<NamedProperty> {
        const auto open{ name.find( '[' ) };
        const auto close{ name.rfind( "]." ) };

        if ( open == eastl::string_view::npos || close == eastl::string_view::npos || close <= open + 1 ) {
            return nullptr;
        }

        const auto component{ name.substr( 0, open ) };
        const auto *kind{ FindNamedKind( name.substr( close + 2 ) ) };
        auto entry{ name.substr( open + 1, close - open - 1 ) };
        eastl::string_view owner{};

        // A field or an entry has no slash in its name, but the path before it may.
        if ( component == kScript || component == kCollection ) {
            const auto slash{ entry.rfind( '/' ) };

            if ( slash == eastl::string_view::npos ) {
                return nullptr;
            }

            owner = entry.substr( 0, slash );
            entry = entry.substr( slash + 1 );
        }

        if ( !kind || entry.empty() ) {
            return nullptr;
        }

        auto made{ eastl::make_unique<NamedProperty>() };
        made->mName = name;
        // What people know it by: the class of a script, the file of a collection.
        made->mComponent = component == kScript ? owner : component == kCollection ? owner.substr( owner.rfind( '/' ) + 1 ) : component;
        made->mOwner = owner;
        made->mEntry = entry;
        made->mProperty = {
            .mName = made->mName.c_str(),
            .mComponent = made->mComponent.c_str(),
            .mProperty = made->mEntry.c_str(),
            .mKind = kind->mKind,
            .mChannels = kind->mChannels,
            .mOwner = made->mOwner.c_str(),
        };
        auto &property{ made->mProperty };

        if ( component == kParticles ) {
            property.mExists = &HasParticleParameter;
            property.mRead = &ReadParticleParameter;
            property.mWrite = &WriteParticleParameter;
        }
        else if ( component == kMaterial ) {
            property.mExists = &HasMaterialParameter;
            property.mRead = &ReadMaterialParameter;
            property.mWrite = &WriteMaterialParameter;
        }
        else if ( component == kCollection ) {
            property.mExists = &HasMaterialParameter;
            property.mRead = &ReadCollectionEntry;
            property.mWrite = &WriteCollectionEntry;
        }
        else if ( component == kScript ) {
            property.mExists = &HasField;
            property.mRead = &ReadFieldValue;
            property.mWrite = &WriteFieldValue;
        }
        else {
            return nullptr;
        }

        return made;
    }

    static auto FindNamedProperty( const eastl::string_view name ) -> const AnimatableProperty * {
        static std::mutex sMutex{};
        static ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<NamedProperty>> sProperties{};
        const std::lock_guard lock{ sMutex };
        const eastl::string key{ name };

        if ( const auto found{ sProperties.find( key ) }; found != sProperties.end() ) {
            return &found->second->mProperty;
        }

        auto made{ MakeNamedProperty( name ) };

        if ( !made ) {
            return nullptr;
        }

        return &sProperties.emplace( key, eastl::move( made ) ).first->second->mProperty;
    }

    auto FindAnimatableProperty( const eastl::string_view name ) -> const AnimatableProperty * {
        const auto properties{ GetAnimatableProperties() };
        const auto found{ eastl::find_if( properties.begin(), properties.end(), [name]( const AnimatableProperty &property ) {
            return name == property.mName;
        } ) };

        return found != properties.end() ? &*found : FindNamedProperty( name );
    }

    auto CollectNamedProperties( scene::Actor &actor ) -> eastl::vector<const AnimatableProperty *> {
        eastl::vector<const AnimatableProperty *> named{};
        const auto add{ [&]( const eastl::string_view component, const eastl::string_view owner, const eastl::string_view entry, const eastl::string_view kind ) {
            if ( kind.empty() ) {
                return;
            }

            if ( const auto *property{ FindNamedProperty( MakeName( component, owner, entry, kind ) ) } ) {
                named.push_back( property );
            }
        } };

        if ( actor.HasComponent<particles::ParticleSimulatorComponent>() ) {
            if ( const auto &effect{ actor.GetComponent<particles::ParticleSimulatorComponent>().GetEffect() } ) {
                for ( const auto &parameter: effect->GetParameters() ) {
                    add( kParticles, {}, parameter.mName, GetKindName( parameter.mKind ) );
                }
            }
        }

        if ( const auto surface{ FindSurface( actor ) } ) {
            for ( const auto &parameter: surface->GetGraph()->GetParameters() ) {
                add( parameter.mCollection.empty() ? kMaterial : kCollection, parameter.mCollection, parameter.mName, GetKindName( parameter.mDefault.mType ) );
            }
        }

        if ( actor.HasComponent<scene::BehaviourComponent>() ) {
            for ( const auto &slot: actor.GetComponent<scene::BehaviourComponent>().GetSlots() ) {
                if ( const auto schema{ BehaviourRuntimes::FindSchema( slot.mLanguage, slot.mSource, slot.mClassName ) } ) {
                    for ( const auto &field: schema->mFields ) {
                        add( kScript, GetBehaviourClassName( slot ), field.mName, field.mHidden ? eastl::string_view{} : GetKindName( field ) );
                    }
                }
            }
        }

        return named;
    }

    // ---------------------------------------------------------------- Reading and writing

    auto TryRead( const AnimatableProperty &property, scene::Actor &actor, float4 &value ) -> bool {
        if ( !property.mExists( property, actor ) ) {
            return false;
        }

        try {
            value = property.mRead( property, actor );
            return true;
        } catch ( const ScriptError & ) {
            return false;
        }
    }

    auto TryWrite( const AnimatableProperty &property, scene::Actor &actor, const float4 &value ) -> bool {
        if ( !property.mExists( property, actor ) ) {
            return false;
        }

        try {
            property.mWrite( property, actor, value );
            return true;
        } catch ( const ScriptError & ) {
            return false;
        }
    }

}// namespace mikoto::scripting::api
