#ifndef FOUNTAIN_HH
#define FOUNTAIN_HH

#include <random>
#include <vector>

#include <MikotoScript.hh>

// Station 4: throws balls from a pool. It makes copies of its hidden template with
// Actor::Instantiate until the pool is full, then reuses the oldest ( SetActive ) instead of making
// more. X destroys the pool ( Actor::Destroy ) and it fills again.
MKT_CLASS()
class Fountain final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Range = ( 1, 32 ) )
    int PoolSize{ 12 };

    MKT_PROPERTY( Tooltip = "Seconds between balls." )
    float Interval{ 0.35f };

    MKT_PROPERTY( Tooltip = "Metres per second upward, with a little scatter." )
    float LaunchSpeed{ 5.0f };

    MKT_PROPERTY()
    std::string ReadoutName{ "Pool readout / C++" };

private:
    auto Throw() -> void;

    std::vector<mikoto::script::Actor> mPool{};
    std::optional<mikoto::script::Actor> mTemplate{};
    std::optional<mikoto::script::Text> mReadout{};
    std::mt19937 mRandom{ 46 };
    float mUntilNext{};
    std::size_t mNext{};
    int mMade{};
};

#endif// FOUNTAIN_HH
