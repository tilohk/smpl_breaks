#pragma once

// Which loop plays in which period of the chain (plain C++, no JUCE).
// A period is one "Switch Every" length; period p covers steps
// [p * stepsPerPeriod, (p + 1) * stepsPerPeriod).

#include "engine/Loop.h"
#include "engine/Random.h"

#include <array>

namespace engine
{
enum class Order { sequential = 0, random = 1 };

// Index (0..n-1) of the candidate playing in `period`.
//   sequential: 0, 1, 2, ... in order
//   random:     independent pick every period (repeats possible)
inline int chainIndex (Order order, long long period, int n)
{
    if (n <= 1)
        return 0;
    if (order == Order::random)
        return static_cast<int> (hashOf (Salt::chainRandom, period) % static_cast<std::uint64_t> (n));
    return static_cast<int> (floorMod (period, n));
}

// Everything the player needs to pick a loop for a step; rebuilt every block.
struct ChainSetup
{
    static constexpr int maxSlots = 4;

    std::array<const Loop*, maxSlots> slots {}; // active, loaded slots in slot order
    int numSlots = 0;

    Order order = Order::sequential;
    double switchBeats = 4.0;
    float sliceMix = 0.0f;

    void addSlot (const Loop* l)
    {
        if (l != nullptr && numSlots < maxSlots)
            slots[static_cast<size_t> (numSlots++)] = l;
    }

    const Loop* loopForPeriod (long long period) const
    {
        if (numSlots == 0)
            return nullptr;
        return slots[static_cast<size_t> (chainIndex (order, period, numSlots))];
    }

    // Slice Mix: a different loop than `main`, chosen per step.
    const Loop* otherLoop (long long step, const Loop* main) const
    {
        int others = 0;
        std::array<const Loop*, maxSlots> pool {};
        for (int i = 0; i < numSlots; ++i)
            if (slots[static_cast<size_t> (i)] != main)
                pool[static_cast<size_t> (others++)] = slots[static_cast<size_t> (i)];
        if (others == 0)
            return nullptr;
        return pool[static_cast<size_t> (hashOf (Salt::sliceMixPick, step) % static_cast<std::uint64_t> (others))];
    }
};
} // namespace engine
