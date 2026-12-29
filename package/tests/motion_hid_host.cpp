// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../sensors/MotionHID.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <initializer_list>

int main() {
    const unsigned usages[] = {0x73, 0x7a, 0x8b};
    const unsigned axes[] = {0x53, 0x57, 0x85};
    const double scale[] = {-1000 / 9.80665, 180000 / std::acos(-1.), 1000};
    for (unsigned i = 0; i < 3; ++i) {
        uint8_t desc[34];
        motionDescriptor(i, desc);
        assert(desc[1] == 0x20 && desc[3] == usages[i] && desc[33] == 0xc0);
        for (unsigned axis = 0; axis < 3; ++axis)
            assert(desc[23 + 3 * axis] == axes[i] + axis);
        int32_t report;
        for (float value : {0.f, -9.80665f, 9.80665f, 1.f, -1.5707963f, 45.781f, -78.04f, 0.00001f}) {
            uint32_t bits;
            std::memcpy(&bits, &value, sizeof bits);
            assert(motionScale(i, bits, &report));
            assert(std::fabs(report - value * scale[i]) < 0.51);
        }
        for (uint32_t bits : {0x7f800000u, 0x7fc00000u, 0xff7fffffu})
            assert(!motionScale(i, bits, &report));
    }
    TiltZeroKS tz{};
    int32_t flat_a[3] = {5, -10, -1000};
    int32_t flat_g[3] = {1200, -150, 45};
    bool learned = false;
    for (uint32_t t = 0; t <= 4000; t += 100)
        if (tz.update(t, flat_a, flat_g)) learned = true;
    assert(learned && tz.bias[0] == 1200 && tz.bias[1] == -150 && tz.bias[2] == 45);
    int32_t corr[3] = {1200, -150, 45};
    tz.apply(corr);
    assert(corr[0] == 0 && corr[1] == 0 && corr[2] == 0);
    // Tilted samples must never update bias
    int32_t tilted_a[3] = {500, 0, -866};
    int32_t other_g[3] = {10, 20, 30};
    for (uint32_t t = 5000; t <= 9000; t += 100)
        assert(!tz.update(t, tilted_a, other_g));
    assert(tz.bias[2] == 45);
}
