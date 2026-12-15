#include <nanobench.h>
#include <thirdparty/doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdint>

// Benchmarks insertion and removal in multiple different containers.
// This uses a very fast random generator.
// NOLINTNEXTLINE
TEST_CASE("test_exact_iters_and_epochs") {

    ankerl::nanobench::Bench bench;
    size_t x = 0;
    bench.epochs(7).epochIterations(123).run("++x", [&] {
        ++x;
    });
    REQUIRE(x == bench.epochs() * bench.epochIterations());

    int y = 0;
    bench.epochs(1).epochIterations(77).run("++y", [&] {
        ++y;
    });
    REQUIRE(y == bench.epochs() * bench.epochIterations());

    // one benchmark
    REQUIRE(bench.results().size() == 2);

    {
        // check first result
        auto const& r = bench.results()[0];
        REQUIRE(r.size() == 7U); // each epoch has a result
        for (size_t i = 0; i < r.size(); ++i) {
            REQUIRE(static_cast<int>(std::lround(r.get(
                        i, ankerl::nanobench::Result::Measure::iterations))) ==
                    123);
        }
        REQUIRE(static_cast<int>(std::lround(
                    r.sum(ankerl::nanobench::Result::Measure::iterations))) ==
                7 * 123);
    }

    {
        // check second result
        auto const& r = bench.results()[1];
        REQUIRE(r.size() == 1U); // each epoch has a result
        for (size_t i = 0; i < r.size(); ++i) {
            REQUIRE(static_cast<int>(std::lround(r.get(
                        i, ankerl::nanobench::Result::Measure::iterations))) ==
                    77);
        }
        REQUIRE(static_cast<int>(std::lround(
                    r.sum(ankerl::nanobench::Result::Measure::iterations))) ==
                1 * 77);
    }
}

// NOLINTNEXTLINE
TEST_CASE("test_do_not_optimize_away_keeps_writes_to_a_captured_variable") {
    int count = 0;
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .performanceCounters(false)
        .warmup(0)
        .epochs(3)
        .epochIterations(5)
        .run([&] {
            ++count;
            ankerl::nanobench::doNotOptimizeAway(count);
        });
    CHECK(count == 15);

    // GCC 12 to 16 lose writes to a double on x86-64 at -O2 and -O3, even
    // where they keep the int above.
    // float and double take a vector register operand instead, long double
    // does not fit one.
    double d = 1.0;
    float f = 1.0F;
    long double ld = 1.0L;
    uint64_t u = 1;
    bench.run([&] {
        d *= 2.0;
        ankerl::nanobench::doNotOptimizeAway(d);
        f *= 2.0F;
        ankerl::nanobench::doNotOptimizeAway(f);
        ld *= 2.0L;
        ankerl::nanobench::doNotOptimizeAway(ld);
        u += u;
        ankerl::nanobench::doNotOptimizeAway(u);
    });
    CHECK(d == doctest::Approx(32768.0));
    CHECK(f == doctest::Approx(32768.0));
    CHECK(static_cast<double>(ld) == doctest::Approx(32768.0));
    CHECK(u == UINT64_C(32768));

    // An odd-sized object need not fit a register operand.
    char bytes[3] = {};
    ankerl::nanobench::doNotOptimizeAway(bytes);
}

// epochIterations() promises that *exactly* that many iterations are run per
// epoch. That promise used to be broken as soon as warmup() was also set: the
// warmup epoch switched into upscaling instead of measuring, so the first
// epochs ran with a calculated number of iterations instead of the requested
// one - which also mixes wildly different epoch sizes into the median.
// NOLINTNEXTLINE
TEST_CASE("test_warmup_with_exact_iters") {
    uint64_t const warmup = 100;
    uint64_t const epochIterations = 1000;
    size_t const epochs = 5;

    ankerl::nanobench::Rng rng(123);
    uint64_t numCalls = 0;

    ankerl::nanobench::Bench bench;
    bench.epochs(epochs)
        .epochIterations(epochIterations)
        .warmup(warmup)
        .run("warmup + epochIterations", [&] {
            ++numCalls;
            ankerl::nanobench::doNotOptimizeAway(rng());
        });

    // warmup iterations are run, but not measured
    REQUIRE(numCalls == warmup + epochs * epochIterations);

    auto const& r = bench.results().front();
    REQUIRE(r.size() == epochs);
    for (size_t i = 0; i < r.size(); ++i) {
        REQUIRE(static_cast<int>(std::lround(r.get(
                    i, ankerl::nanobench::Result::Measure::iterations))) ==
                static_cast<int>(epochIterations));
    }
}

// NOLINTNEXTLINE
TEST_CASE("test_zero_ticks_after_warmup") {
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .performanceCounters(false)
        .warmup(100)
        .epochIterations(0)
        .minEpochIterations(3)
        .epochs(3);
    ankerl::nanobench::detail::IterationLogic logic(bench, false);
    auto const& pc = ankerl::nanobench::detail::performanceCounters();
    auto const target = std::chrono::duration_cast<std::chrono::nanoseconds>(
        ankerl::nanobench::detail::targetRuntimePerEpoch(bench));

    // A warmup that reaches the target skips calibration.
    logic.add(target, pc);
    auto const calibrated = logic.numIters();
    REQUIRE(calibrated > bench.minEpochIterations());
    logic.add(std::chrono::nanoseconds(0), pc);
    CHECK(logic.numIters() == calibrated);

    // With no target there is no calibration to preserve.
    bench.minEpochTime(std::chrono::nanoseconds(0))
        .maxEpochTime(std::chrono::nanoseconds(0));
    ankerl::nanobench::detail::IterationLogic zero(bench, false);
    zero.add(std::chrono::nanoseconds(0), pc);
    CHECK(zero.numIters() == bench.minEpochIterations());
}
