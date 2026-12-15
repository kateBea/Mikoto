#ifndef COLOR_SCHEME_HH
#define COLOR_SCHEME_HH

#include <MikotoScript.hh>

// Station 7: data in a file of its own ( Unity's ScriptableObject ). Create one from the Content
// Browser ( Create > Scriptable asset > Color scheme ( C++ ) ); the Warm and Cool files here are two.
MKT_CLASS( Menu = "Color scheme ( C++ )", FileName = "Color scheme" )
class ColorScheme final : public mikoto::script::ScriptableAsset {
    MKT_GENERATED_BODY()

public:
    MKT_PROPERTY()
    mikoto::script::Color Primary{ 1.0f, 0.55f, 0.2f, 1.0f };

    MKT_PROPERTY()
    mikoto::script::Color Secondary{ 1.0f, 0.85f, 0.4f, 1.0f };

    MKT_PROPERTY( Tooltip = "Pulses per second." )
    float PulseSpeed{ 1.5f };
};

#endif// COLOR_SCHEME_HH
