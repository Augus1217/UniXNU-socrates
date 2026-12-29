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
}
