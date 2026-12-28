#pragma once
// Early path requires positive readiness from every participant. Keep the
// post-SpringBoard path for ROMs that do not expose all of these milestones.
struct SensorEntryGate {
    static bool early(unsigned elapsedMs, bool channel, unsigned replies,
                      unsigned rails, unsigned touch, int error,
                      unsigned busy, unsigned done, unsigned late) {
        return elapsedMs>=4000u && channel && replies>=7 && rails==3 &&
               touch>=4 && !error && !busy && done && !late;
    }
    bool seen=false;
    int first=0;
    bool ready(unsigned ui, int presents, bool channel) {
        if (!ui || presents<=0) return false;
        if (!seen || presents<first) {
            seen=true;
            first=presents;
            return false;
        }
        return channel && presents>first;
    }
};
