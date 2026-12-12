// Diagnostic for unit_compare_resolves_a_two_fold_difference. Not part of the library.
#define ANKERL_NANOBENCH_IMPLEMENT
#include <nanobench.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

struct Work {
    uint64_t state = 1;
    void step() {
        state = state * UINT64_C(6364136223846793005) + 1U;
        ankerl::nanobench::doNotOptimizeAway(state);
    }
};

ankerl::nanobench::Bench quiet(size_t rounds) {
    ankerl::nanobench::Bench bench;
    bench.output(nullptr).epochs(rounds).performanceCounters(false).minEpochTime(std::chrono::microseconds(200));
    return bench;
}

// the test as it is on master: state goes through memory every step
auto memSteps(Work& work, uint64_t count) {
    return [&work, count] {
        for (uint64_t i = 0; i < count; ++i) {
            work.step();
        }
    };
}

// the chain kept in a register
auto regSteps(Work& work, uint64_t count) {
    return [&work, count] {
        auto s = work.state;
        for (uint64_t i = 0; i < count; ++i) {
            s = s * UINT64_C(6364136223846793005) + 1U;
            ankerl::nanobench::doNotOptimizeAway(s);
        }
        work.state = s;
    };
}

struct Stats {
    int fails = 0;
    std::vector<double> rel;
};

template <typename Make>
void trial(char const* variant, Make make, bool swapped, int trialNo, Stats& stats) {
    Work a;
    Work b;
    auto const opA = make(a, 32);
    auto const opB = make(b, 64);
    auto const result = swapped ? quiet(52).compare("64", opB, "32", opA) : quiet(52).compare("32", opA, "64", opB);
    // normalise so 0.5 is the truth either way
    auto rel = result[1].relative;
    auto lo = result[1].relativeLow;
    auto hi = result[1].relativeHigh;
    if (swapped) {
        auto const l = 1.0 / hi;
        hi = 1.0 / lo;
        lo = l;
        rel = 1.0 / rel;
    }
    stats.rel.push_back(rel);
    bool const fail = !(hi < 1.0) || !(rel < 0.8) || !(rel > 0.35);
    if (fail) {
        ++stats.fails;
        std::printf("FAIL %s%s trial %d: rel %.3f CI [%.3f .. %.3f]\n", variant, swapped ? "-swapped" : "", trialNo, rel, lo, hi);
        // per round, ns per call of the 32 side and the 64 side, in the order they were added
        auto const& r32 = swapped ? result[1].result : result[0].result;
        auto const& r64 = swapped ? result[0].result : result[1].result;
        using M = ankerl::nanobench::Result::Measure;
        std::printf("  iters/epoch %.0f\n  ns32/ns64:", r32.size() > 0 ? r32.get(0, M::iterations) : 0.0);
        for (size_t i = 0; i < r32.size() && i < r64.size(); ++i) {
            std::printf(" %.1f/%.1f", r32.get(i, M::elapsed) * 1e9, r64.get(i, M::elapsed) * 1e9);
        }
        std::printf("\n");
    }
}

void summary(char const* name, Stats& s) {
    std::sort(s.rel.begin(), s.rel.end());
    auto q = [&](double p) { return s.rel[static_cast<size_t>(p * static_cast<double>(s.rel.size() - 1))]; };
    std::printf("SUMMARY %-14s fails %3d/%zu  rel min %.3f p10 %.3f p50 %.3f p90 %.3f max %.3f\n", name, s.fails, s.rel.size(),
                q(0.0), q(0.1), q(0.5), q(0.9), q(1.0));
}

} // namespace

int main(int argc, char** argv) {
    int const n = argc > 1 ? std::atoi(argv[1]) : 100;
    Stats mem;
    Stats memSwapped;
    Stats reg;
    for (int i = 0; i < n; ++i) {
        trial("mem", memSteps, false, i, mem);
        trial("mem", memSteps, true, i, memSwapped);
        trial("reg", regSteps, false, i, reg);
    }
    summary("mem", mem);
    summary("mem-swapped", memSwapped);
    summary("reg", reg);
}
