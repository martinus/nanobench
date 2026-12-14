#include <nanobench.h>
#include <thirdparty/doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// NOLINTNEXTLINE
TEST_CASE("unit_setup_time_is_excluded_from_measurement") {
    size_t setupCalls = 0;
    size_t benchCalls = 0;
    auto const op = [&] {
        ankerl::nanobench::doNotOptimizeAway(++benchCalls);
    };

    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .warmup(0)
        .epochs(3)
        .minEpochIterations(3)
        .performanceCounters(false);
    bench
        .setup([&] {
            ++setupCalls;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        })
        .run(op);

    REQUIRE(setupCalls == 3);
    REQUIRE(benchCalls == 3);

    // Setup sleeps 50ms per epoch, but measured time should be near zero
    double const elapsedS = bench.results().back().median(
        ankerl::nanobench::Result::Measure::elapsed);
    REQUIRE(elapsedS < 0.01);

    bench.run(op);
    REQUIRE(bench.results().back().median(
                ankerl::nanobench::Result::Measure::iterations) >= 3.0);
}

// NOLINTNEXTLINE
TEST_CASE("unit_setup_runs_before_each_epoch") {
    std::vector<char> callSequence;

    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .warmup(0)
        .epochs(2)
        .epochIterations(3)
        .performanceCounters(false);
    bench
        .setup([&] {
            callSequence.push_back('S');
        })
        .run([&] {
            callSequence.push_back('R');
            bench.epochIterations(4);
        });

    REQUIRE(callSequence ==
            std::vector<char>{'S', 'R', 'R', 'R', 'S', 'R', 'R', 'R', 'R'});
    REQUIRE(bench.epochIterations() == 4);
}

// The named overloads exist so that adding a setup to an existing benchmark
// does not force its call site to switch to name(). NOLINTNEXTLINE
TEST_CASE("unit_setup_named_run") {
    std::vector<char> callSequence;

    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .warmup(0)
        .epochs(3)
        .minEpochIterations(3)
        .performanceCounters(false);
    bench
        .setup([&] {
            callSequence.push_back('S');
        })
        .run("named", [&] {
            callSequence.push_back('R');
        });

    REQUIRE(bench.results().size() == 1);
    REQUIRE(bench.results().back().config().mBenchmarkName == "named");
    std::vector<char> const alternating{'S', 'R', 'S', 'R', 'S', 'R'};
    REQUIRE(callSequence == alternating);

    std::string const asString = "named too";
    bench.setup([&] {}).run(asString, [] {});
    REQUIRE(bench.results().back().config().mBenchmarkName == asString);
}

// setup() switches to one call per epoch by setting epochIterations(1) for
// the duration of run(). If an exception skipped putting 0 back, every later
// run() on the same Bench would quietly stop sizing its epochs. NOLINTNEXTLINE
TEST_CASE("unit_setup_restores_epoch_iterations_when_op_throws") {
    ankerl::nanobench::Bench bench;
    bench.output(nullptr).warmup(0).epochs(3).performanceCounters(false);

    size_t calls = 0;
    auto const throwOnSecondCall = [&] {
        bench.setup([] {}).run([&] {
            if (++calls == 2) {
                throw std::runtime_error("op failed");
            }
        });
    };
    CHECK_THROWS_AS(throwOnSecondCall(), std::runtime_error);
    REQUIRE(bench.epochIterations() == 0);

    int x = 0;
    bench.run([&] {
        ankerl::nanobench::doNotOptimizeAway(++x);
    });
    REQUIRE(bench.results().back().median(
                ankerl::nanobench::Result::Measure::iterations) > 1.0);
}

namespace {

// Same rule as nanobench's own: unset, or set to "0".
bool warningsEnabled() {
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    char const* const suppress = std::getenv("NANOBENCH_SUPPRESS_WARNINGS");
    return suppress == nullptr || std::string(suppress) == "0";
}

// The table line that carries the given benchmark name, or empty.
std::string rowOf(std::string const& table, std::string const& name) {
    std::istringstream lines(table);
    std::string line;
    std::string row;
    while (row.empty() && std::getline(lines, line)) {
        if (line.find("`" + name + "`") != std::string::npos) {
            row = line;
        }
    }
    return row;
}

// The number that follows `prefix` in the row, or 0 when the prefix is not
// there.
uint64_t numberAfter(std::string const& row, std::string const& prefix) {
    auto const at = row.find(prefix);
    if (at == std::string::npos) {
        return 0;
    }
    return std::stoull(row.substr(at + prefix.size()));
}

} // namespace

// setup() measures one call per epoch, and every epoch includes a call to the
// clock that costs about as much as a fast op. The result is biased rather
// than noisy, and on a coarse clock every epoch reads the same, so err% alone
// would show 0.0% for a number that is far off. NOLINTNEXTLINE
TEST_CASE("unit_setup_warns_when_an_epoch_is_too_short_for_the_clock") {
    if (!warningsEnabled()) {
        MESSAGE("NANOBENCH_SUPPRESS_WARNINGS is set, skipping");
        return;
    }
    std::ostringstream out;
    ankerl::nanobench::Bench bench;
    bench.output(&out)
        .title("epoch too short for the clock")
        .epochs(5)
        .performanceCounters(false);

    int x = 0;
    bench
        .setup([&] {
            x = 0;
        })
        .run("tiny", [&] {
            ankerl::nanobench::doNotOptimizeAway(++x);
        });
    bench.setup([] {}).run("one millisecond", [] {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });

    // What counts is the whole epoch, not one call: a thousand calls of a
    // loop over a thousand increments are far above any clock's resolution
    // even where a single call alone might not be.
    bench.epochIterations(1000).setup([] {}).run("long epoch", [&] {
        for (int i = 0; i < 1000; ++i) {
            ankerl::nanobench::doNotOptimizeAway(++x);
        }
    });

    // the same note without a setup, where raising the count has no catch
    bench.epochIterations(1).run("tiny, no setup", [&] {
        ankerl::nanobench::doNotOptimizeAway(++x);
    });

    auto const tiny = rowOf(out.str(), "tiny");
    INFO(out.str());
    REQUIRE(tiny.find(":wavy_dash:") != std::string::npos);
    REQUIRE(tiny.find("Too short for the clock with ~1.0 iters.") !=
            std::string::npos);

    // The suggestion is scaled up to what automatic sizing would aim for: a
    // target of at most 100ms (maxEpochTime) over an epoch counted as at least
    // one clock tick, which is no shorter than 1ns on any clock there is.
    // With a setup, the advice says what following it means: more calls per
    // setup. For an op that consumes its input that would undo the setup.
    auto const suggested = numberAfter(
        tiny,
        "If calls can share one setup, increase `epochIterations` to e.g. ");
    CHECK(suggested >= 10);
    CHECK(suggested <= 100000000);

    // a millisecond is far above any clock's resolution
    auto const slow = rowOf(out.str(), "one millisecond");
    REQUIRE(!slow.empty());
    CHECK(slow.find("Too short") == std::string::npos);

    auto const longEpoch = rowOf(out.str(), "long epoch");
    REQUIRE(!longEpoch.empty());
    CHECK(longEpoch.find("Too short") == std::string::npos);

    auto const noSetup = rowOf(out.str(), "tiny, no setup");
    CHECK(noSetup.find("Too short for the clock with ~1.0 iters. Increase "
                       "`epochIterations` to e.g. ") != std::string::npos);
}

// NOLINTNEXTLINE
TEST_CASE("unit_too_short_suggestion_exceeds_the_current_count") {
    if (!warningsEnabled()) {
        MESSAGE("NANOBENCH_SUPPRESS_WARNINGS is set, skipping");
        return;
    }
    std::ostringstream out;
    ankerl::nanobench::Bench bench;
    bench.output(&out)
        .title("lowered target")
        .name("lowered")
        .warmup(0)
        .epochs(1)
        .clockResolutionMultiple(1)
        .minEpochTime(std::chrono::nanoseconds(0))
        .epochIterations(1)
        .performanceCounters(false);
    auto const tick = std::chrono::duration_cast<std::chrono::nanoseconds>(
        ankerl::nanobench::detail::targetRuntimePerEpoch(bench));
    ankerl::nanobench::detail::IterationLogic logic(bench, false);
    logic.add(tick * 99, ankerl::nanobench::detail::performanceCounters());

    INFO(out.str());
    CHECK(numberAfter(rowOf(out.str(), "lowered"),
                      "Increase `epochIterations` to e.g. ") ==
          1); // TODO: Suggest a larger count.

    // Three calls would still take only 90 ticks.
    bench.name("round up");
    ankerl::nanobench::detail::IterationLogic roundUp(bench, false);
    roundUp.add(tick * 30, ankerl::nanobench::detail::performanceCounters());
    CHECK(numberAfter(rowOf(out.str(), "round up"),
                      "Increase `epochIterations` to e.g. ") ==
          3); // TODO: Three calls still fall short.

    bench.name("zero ticks");
    ankerl::nanobench::detail::IterationLogic zero(bench, false);
    zero.add(std::chrono::nanoseconds(0),
             ankerl::nanobench::detail::performanceCounters());
    CHECK(numberAfter(rowOf(out.str(), "zero ticks"),
                      "Increase `epochIterations` to e.g. ") == 100);

    bench.name("at threshold");
    ankerl::nanobench::detail::IterationLogic atThreshold(bench, false);
    atThreshold.add(tick * 100,
                    ankerl::nanobench::detail::performanceCounters());
    auto const row = rowOf(out.str(), "at threshold");
    REQUIRE(!row.empty());
    using Seconds = std::chrono::duration<double>;
    bool const roundedDown = Seconds(tick * 100) < Seconds(tick) * 100;
    CHECK((row.find("Too short") != std::string::npos) ==
          roundedDown); // TODO: Exactly 100 ticks is enough.
}

// NOLINTNEXTLINE
TEST_CASE("unit_too_short_uses_epoch_duration_with_varying_iterations") {
    if (!warningsEnabled()) {
        MESSAGE("NANOBENCH_SUPPRESS_WARNINGS is set, skipping");
        return;
    }
    std::ostringstream out;
    ankerl::nanobench::Bench bench;
    bench.output(&out)
        .title("varying iterations")
        .name("varying")
        .warmup(0)
        .epochs(3)
        .clockResolutionMultiple(1)
        .minEpochTime(std::chrono::nanoseconds(0))
        .epochIterations(1)
        .performanceCounters(false);
    auto const tick = std::chrono::duration_cast<std::chrono::nanoseconds>(
        ankerl::nanobench::detail::targetRuntimePerEpoch(bench));
    auto const& pc = ankerl::nanobench::detail::performanceCounters();
    ankerl::nanobench::detail::IterationLogic logic(bench, false);

    // All three epochs take ten ticks. Their iteration counts are 1, 1 and 100.
    logic.add(tick * 10, pc);
    bench.epochIterations(100);
    logic.add(tick * 10, pc);
    REQUIRE(logic.numIters() == 100);
    logic.add(tick * 10, pc);

    INFO(out.str());
    CHECK(rowOf(out.str(), "varying").find("Too short for the clock") ==
          std::string::npos); // TODO: Each epoch took only ten ticks.

    bench.name("one slow epoch").epochIterations(1);
    ankerl::nanobench::detail::IterationLogic outlier(bench, true);
    outlier.add(tick, pc);
    outlier.add(tick, pc);
    outlier.add(tick * 300, pc);
    auto const row = rowOf(out.str(), "one slow epoch");
    REQUIRE(!row.empty());
    CHECK(row.find("Too short for the clock") != std::string::npos);

    // The per-epoch estimates are 1, 100 and 200 calls. The median count and
    // median time come from different epochs.
    bench.name("mixed costs").epochIterations(1);
    ankerl::nanobench::detail::IterationLogic mixed(bench, false);
    bench.epochIterations(10);
    mixed.add(tick * 100, pc);
    bench.epochIterations(100);
    mixed.add(tick * 10, pc);
    mixed.add(tick * 50, pc);
    auto const estimate = numberAfter(rowOf(out.str(), "mixed costs"),
                                      "Increase `epochIterations` to e.g. ");
    CHECK(estimate == 100);

    bench.epochIterations(1);
    // With a one-tick median, scaling the mean count would suggest 3400 calls.
    bench.name("one tick per call");
    ankerl::nanobench::detail::IterationLogic scaled(bench, false);
    scaled.add(tick, pc);
    bench.epochIterations(100);
    scaled.add(tick, pc);
    scaled.add(tick * 100, pc);
    CHECK(numberAfter(rowOf(out.str(), "one tick per call"),
                      "Increase `epochIterations` to e.g. ") == 100);

    // Automatic sizing raises the count after each short epoch. One slow
    // epoch can then pull the median estimate below the median count.
    bench.name("automatic mixed costs")
        .epochIterations(0)
        .minEpochIterations(100)
        .clockResolutionMultiple(100);
    ankerl::nanobench::detail::IterationLogic automatic(bench, false);
    automatic.add(tick * 80, pc);
    automatic.add(tick * 80, pc);
    automatic.add(tick * 300, pc);
    auto const warning = rowOf(out.str(), "automatic mixed costs");
    INFO(warning);
    auto const current = numberAfter(warning, "Too short for the clock with ~");
    auto const suggested =
        numberAfter(warning, "Increase `minEpochIterations` to e.g. ");
    REQUIRE(!warning.empty());
    CHECK((current == 0 ||
           suggested <= current)); // TODO: Warn and suggest a larger count.
}

// Automatic sizing aims at clockResolutionMultiple() resolutions, so lowering
// it - and minEpochTime(), which would otherwise hold the epoch at 1ms - gives
// epochs as short as any exact count can. They carry the same Clock::now()
// bias, and used to go unmarked because only an exact count was checked. With
// no exact count, minEpochIterations() is the setting to name. NOLINTNEXTLINE
TEST_CASE("unit_too_short_is_found_under_automatic_sizing") {
    if (!warningsEnabled()) {
        MESSAGE("NANOBENCH_SUPPRESS_WARNINGS is set, skipping");
        return;
    }
    std::ostringstream out;
    ankerl::nanobench::Bench bench;
    bench.output(&out)
        .title("automatic sizing, lowered target")
        .epochs(5)
        .clockResolutionMultiple(1)
        .minEpochTime(std::chrono::nanoseconds(0))
        .performanceCounters(false);
    int x = 0;
    bench.run("automatic", [&] {
        ankerl::nanobench::doNotOptimizeAway(++x);
    });

    INFO(out.str());
    auto const row = rowOf(out.str(), "automatic");
    CHECK(row.find("Too short for the clock") != std::string::npos);
    CHECK(numberAfter(row, "Increase `minEpochIterations` to e.g. ") >= 2);
}

// An exact epochIterations() ignores minEpochIterations(), so advice to raise
// the latter would change nothing. setup() makes the count exact. Epochs
// alternate between 1ms and 5ms of busy waiting, which makes the spread
// certain. Not sleep_for: Windows rounds both up to its ~15.6ms timer tick,
// and the epochs come out the same. NOLINTNEXTLINE
TEST_CASE("unit_unstable_note_names_the_setting_that_applies") {
    if (!warningsEnabled()) {
        MESSAGE("NANOBENCH_SUPPRESS_WARNINGS is set, skipping");
        return;
    }
    std::ostringstream out;
    ankerl::nanobench::Bench bench;
    bench.output(&out)
        .title("unstable note")
        .warmup(0)
        .epochs(4)
        .performanceCounters(false);

    bool longOne = false;
    bench
        .setup([&] {
            longOne = !longOne;
        })
        .run("alternating", [&] {
            auto const until = std::chrono::steady_clock::now() +
                               std::chrono::milliseconds(longOne ? 5 : 1);
            while (std::chrono::steady_clock::now() < until) {
            }
        });

    auto const row = rowOf(out.str(), "alternating");
    INFO(out.str());
    REQUIRE(row.find("Unstable with ~1.0 iters.") != std::string::npos);
    CHECK(row.find("If calls can share one setup, increase `epochIterations` "
                   "to e.g. 10)") != std::string::npos);
    CHECK(row.find("minEpochIterations") == std::string::npos);
}

// The notes are the exception: a row that is long enough and steady gets
// none. A single epoch makes that certain, since one epoch has an err% of
// exactly 0 - an assertion about a real spread could flake. NOLINTNEXTLINE
TEST_CASE("unit_steady_row_has_no_note") {
    std::ostringstream out;
    ankerl::nanobench::Bench bench;
    bench.output(&out).title("steady row").epochs(1).performanceCounters(false);
    bench.run("busy millisecond", [] {
        auto const until =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
        while (std::chrono::steady_clock::now() < until) {
        }
    });

    auto const row = rowOf(out.str(), "busy millisecond");
    INFO(out.str());
    REQUIRE(!row.empty());
    CHECK(row.find(":wavy_dash:") == std::string::npos);
}
