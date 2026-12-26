#include "X1EAudioPeriods.h"
#include "X1ESoundWireDout.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace x1e_audio;

static void checkDout()
{
    SoundWireTrial trial{};
    uint32_t registers[2][0x1500 / 4]{};
    uint32_t original[2][0x1500 / 4]{};
    constexpr uint32_t ports[] = {0x1124, 0x1164, 0x1424, 0x1464};
    for (uint32_t master = 0; master < 2; ++master) {
        for (uint32_t word = 0; word < 0x1500 / 4; ++word)
            registers[master][word] = master * 0x10000 + word;
        for (uint32_t bank = 0; bank < 4; ++bank) {
            const uint32_t index = ports[bank] / 4;
            registers[master][index] = bank < 2 ? 0xff010007 : 0xff020007;
            registers[master][index + 1] = 1;
        }
    }
    registers[0][0x1128 / 4] = 3;
    registers[0][0x1134 / 4] = 0;
    memcpy(original, registers, sizeof(original));
    auto read = [&](uint32_t master, uint32_t offset) {
        return registers[master][offset / 4];
    };
    bool fail = false;
    auto write = [&](uint32_t master, uint32_t offset, uint32_t value) {
        for (uint32_t port : ports)
            assert(offset != port + 16);
        if (fail && master == 1 && offset == 0x1464 && value == 0x01ff0207)
            return;
        registers[master][offset / 4] = value;
    };
    assert(trial.program(false, read, write));
    for (uint32_t master = 0; master < 2; ++master) {
        for (uint32_t port : ports) {
            assert(read(master, port) == (port < 0x1400 ? 0x01ff0107 : 0x01ff0207));
            assert(read(master, port + 4) == (!master && port == 0x1124 ? 3u : 0u));
            assert(read(master, port + 16) == original[master][(port + 16) / 4]);
            assert(!read(master, port + 20));
        }
    }
    assert(trial.program(true, read, write));
    assert(!memcmp(registers, original, sizeof(original)));
    fail = true;
    assert(!trial.program(false, read, write));
    assert(trial.failure.master == 1 && trial.failure.offset == 0x1464);
    assert(trial.failure.expected == 0x01ff0207 && trial.failure.actual == 0x00020007);
    assert(trial.program(true, read, write));
    assert(trial.failure.offset == 0x1464);
    assert(!memcmp(registers, original, sizeof(original)));
}

// Answers come every 480 frames of host time, each handled up to 144 frames late. The DSP can fall behind by `lost`.
static void checkLead()
{
    constexpr int64_t limit = 960;
    AudioLead lead;
    lead.start();
    int64_t position = 1440, lost = 0, moved = 0;
    unsigned slips = 0;
    auto run = [&](unsigned periods, int64_t driftPer100) {
        for (unsigned i = 0; i < periods; ++i) {
            if (driftPer100 && i % 100 == 0) lost -= driftPer100;
            const int64_t late = (i * 37u) % 145u;
            const int64_t slip = lead.note(position - lost - late, limit);
            if (slip) {
                position -= slip;
                moved -= slip;
                ++slips;
            }
        }
    };
    run(400, 0);
    assert(lead.settled() && !slips && lead.base > 1420 && lead.base <= 1440);
    lost += 480;                        // one lost period is not worth a second glitch
    run(100, 0);
    assert(!slips && lead.driftMin <= -400);
    lost += 960;                        // two more are
    run(100, 0);
    assert(slips == 1 && moved >= 1300 && moved <= 1500 && lead.resyncs == 1);
    run(400, 0);
    assert(slips == 1);
    run(3000, 48);                      // a clock that runs off is caught as well
    assert(slips == 2 && lead.driftMax > limit);
    lead.start();
    assert(!lead.settled() && lead.resyncs == 2);
}

static void checkQuiet()
{
    AudioQuiet quiet;
    quiet.start();
    assert(!quiet.ampsWanted());
    quiet.note(false);
    assert(!quiet.ampsWanted());                // silence from the start
    quiet.note(true);
    assert(quiet.ampsWanted());                 // on with the first sound
    for (uint32_t i = 1; i < AudioQuiet::kPeriods; ++i) {
        quiet.note(false);
        assert(quiet.ampsWanted());             // through a short pause
    }
    quiet.note(false);
    assert(!quiet.ampsWanted());
    for (uint32_t i = 0; i < 1000; ++i) quiet.note(false);
    assert(!quiet.ampsWanted());
    quiet.note(true);
    assert(quiet.ampsWanted());
}

int main()
{
    checkQuiet();
    checkDout();
    checkLead();
    AudioProbes probes;
    assert(probes.demand(10, 3, 0) == 3);
    assert(probes.demand(410, 0, 0) == 2);
    assert(probes.demand(610, 0, 1) == 1);
    assert(probes.demand(620, 1, 2) == 3);
    assert(probes.demand(630, 7, 3) == 0);
    assert(probes.demand(631, 0, 0) == 0);
    AudioPeriods<8> output{}, input{};
    for (uint32_t period = 0; period < 1000; ++period) {
        assert(output.available(period) && input.available(period));
        output.submit(period);
        input.submit(period);
        assert(!output.available(period + 8));
        assert(!input.finish(period + 8));
        if (period >= 3) {
            assert(input.finish(period - 3));
            assert(output.finish(period - 3));
            assert(!output.finish(period - 3));
            assert(input.count == 3 && output.count == 3);
        }
    }
    output = {};
    assert(!output.finish(999));
    output.submit(UINT32_MAX);
    output.submit(0);
    assert(output.finish(0) && output.finish(UINT32_MAX));
    puts("PASS DOUT banks, second master failure, rollback, duplex periods, stop and stale tokens, lead");
}
