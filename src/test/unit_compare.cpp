#include <nanobench.h>
#include <thirdparty/doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// Bench::compare() compares two alternatives paired and interleaved, and
// reports a ratio with a confidence interval instead of a bare percentage.
//
// The statistics are checked here as pure functions, against inputs whose
// answer is known. The end-to-end behaviour is checked for the two things that
// would make the feature worse than useless: claiming a difference between
// identical work, and failing to see one that is really there.
namespace {
namespace nb = ankerl::nanobench::detail;

// something the compiler cannot fold away or hoist out of the measuring loop
struct Work {
    uint64_t state = 1;
    // the multiply wraps on purpose, which -fsanitize=integer flags
    ANKERL_NANOBENCH_NO_SANITIZE("integer")
    void step() {
        state = state * UINT64_C(6364136223846793005) + 1U;
        ankerl::nanobench::doNotOptimizeAway(state);
    }

    // The same steps, with the chain kept in a register. step() goes through
    // memory every time - store, then load it back - and on Intel Xeon runners
    // that round trip has two speeds three times apart, picked anew from one
    // epoch to the next. Where a test needs the time to be proportional to the
    // count, this is the one to use.
    ANKERL_NANOBENCH_NO_SANITIZE("integer")
    void steps(uint64_t count) {
        auto s = state;
        for (uint64_t i = 0; i < count; ++i) {
            s = s * UINT64_C(6364136223846793005) + 1U;
            ankerl::nanobench::doNotOptimizeAway(s);
        }
        state = s;
    }
};

// The same work, with one call somewhere in the middle taking a millisecond -
// a scheduling hiccup, made repeatable. Which call is fixed rather than timed,
// so this behaves the same on a fast machine and a slow one.
//
// A count of zero never hiccups at all, which is how the *same* code goes on
// both sides of a comparison. That matters more than it looks: the branch is
// not free, so putting this against a plain Work compares two operations that
// differ threefold on some machines - 3.04ns a call against 1.01ns on a four
// core cloud VM. The calibration test below was flaky for exactly that
// reason.
struct WorkWithOneHiccup {
    Work work;
    uint64_t callsUntilHiccup;

    explicit WorkWithOneHiccup(uint64_t calls)
        : work()
        , callsUntilHiccup(calls) {}

    void step() {
        if (0 != callsUntilHiccup) {
            --callsUntilHiccup;
            if (0 == callsUntilHiccup) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        work.step();
    }
};

ankerl::nanobench::Bench quiet(size_t rounds) {
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .epochs(rounds)
        .performanceCounters(false)
        .minEpochTime(std::chrono::microseconds(200));
    return bench;
}

} // namespace

// NOLINTNEXTLINE
TEST_CASE("unit_compare_paired_log_ratios") {
    // ln(a) - ln(b) per round, which turns a speedup into a difference
    auto const d =
        nb::pairedLogRatios({std::exp(1.0), std::exp(2.0)}, {1.0, 1.0});
    REQUIRE(d.size() == 2U);
    CHECK(d[0] == doctest::Approx(1.0));
    CHECK(d[1] == doctest::Approx(2.0));

    // equal timings are a ratio of 1, which is 0 in log space
    auto const same = nb::pairedLogRatios({5.0, 5.0}, {5.0, 5.0});
    REQUIRE(same.size() == 2U);
    CHECK(same[0] == doctest::Approx(0.0));
    CHECK(same[1] == doctest::Approx(0.0));

    // A round where either side measured 0 has no ratio: log(0) is -inf, and
    // one of those makes every statistic downstream meaningless. Dropped rather
    // than propagated.
    auto const withZero = nb::pairedLogRatios({1.0, 0.0, 2.0}, {1.0, 1.0, 1.0});
    REQUIRE(withZero.size() == 2U);
    for (auto x : withZero) {
        CHECK_FALSE(std::isinf(x));
        CHECK_FALSE(std::isnan(x));
    }

    // unequal lengths pair up as far as they can
    CHECK(nb::pairedLogRatios({1.0, 2.0, 3.0}, {1.0}).size() == 1U);
    CHECK(nb::pairedLogRatios({}, {1.0}).empty());
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_median_of") {
    CHECK(nb::medianOf({}) == doctest::Approx(0.0));
    CHECK(nb::medianOf({7.0}) == doctest::Approx(7.0));
    CHECK(nb::medianOf({3.0, 1.0, 2.0}) == doctest::Approx(2.0));
    CHECK(nb::medianOf({4.0, 1.0, 3.0, 2.0}) == doctest::Approx(2.5));
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_median_interval_indices") {
    // The sign test: [x_(k), x_(n+1-k)] brackets the median with at least the
    // requested probability, where k is the largest one whose binomial tail
    // still fits in alpha/2. These are the exact answers, worked out from the
    // binomial rather than from this implementation.
    auto idx = [](size_t n, double conf) {
        return nb::medianIntervalIndices(n, conf);
    };

    CHECK(idx(6, 0.95) == std::make_pair(size_t(0), size_t(5)));
    CHECK(idx(8, 0.95) == std::make_pair(size_t(0), size_t(7)));
    CHECK(idx(12, 0.95) == std::make_pair(size_t(2), size_t(9)));
    CHECK(idx(20, 0.95) == std::make_pair(size_t(5), size_t(14)));
    CHECK(idx(52, 0.95) == std::make_pair(size_t(18), size_t(33)));
    CHECK(idx(100, 0.95) == std::make_pair(size_t(39), size_t(60)));

    // A stricter confidence reaches further out into the order statistics,
    // never less far.
    CHECK(idx(52, 0.99) == std::make_pair(size_t(16), size_t(35)));
    CHECK(idx(100, 0.99) == std::make_pair(size_t(36), size_t(63)));
    for (size_t n = 6; n <= 200; ++n) {
        INFO("n = " << n);
        auto const wide = idx(n, 0.99);
        auto const narrow = idx(n, 0.95);
        if (wide.first <= wide.second) {
            CHECK(wide.first <= narrow.first);
            CHECK(wide.second >= narrow.second);
        }
    }

    // Past 1024 pairs, where the tail walk in the test below would underflow.
    // These used a normal approximation at a fixed 95% before, which was off
    // by one at 1026 and ignored a stricter confidence altogether.
    CHECK(idx(1025, 0.95) == std::make_pair(size_t(480), size_t(544)));
    CHECK(idx(1026, 0.95) == std::make_pair(size_t(481), size_t(544)));
    auto const corrected = nb::bonferroniConfidence(2);
    CHECK(idx(1026, corrected) == std::make_pair(size_t(476), size_t(549)));
    CHECK(idx(1026, 0.99) == std::make_pair(size_t(471), size_t(554)));
    CHECK(idx(2000, 0.95) == std::make_pair(size_t(955), size_t(1044)));
    CHECK(idx(4096, 0.95) == std::make_pair(size_t(1984), size_t(2111)));
    CHECK(idx(100000, 0.95) == std::make_pair(size_t(49689), size_t(50310)));

    // Too few observations to make the statement at all. Five rounds cannot
    // support a 95% interval - even the full range only covers 93.75% - and
    // saying so is the honest answer, rather than reporting the range and
    // calling it 95%.
    //
    // Asserted as the exact sentinel, not merely as first > second: {2, 0} and
    // {SIZE_MAX, n} satisfy that too, and both are things this has returned
    // when its guard was broken.
    for (size_t n = 0; n <= 5; ++n) {
        INFO("n = " << n);
        CHECK(idx(n, 0.95) == std::make_pair(size_t(1), size_t(0)));
    }
    CHECK(idx(6, std::numeric_limits<double>::quiet_NaN()) ==
          std::make_pair(size_t(1), size_t(0)));
    // A 99% interval needs eight usable pairs.
    CHECK(idx(6, 0.99).first > idx(6, 0.99).second);
    CHECK(idx(7, 0.99).first > idx(7, 0.99).second);
    CHECK(idx(8, 0.99).first <= idx(8, 0.99).second);

    // The interval is symmetric about the middle: as many order statistics are
    // excluded from each end. An off-by-one at one end only would still look
    // plausible without this.
    for (size_t n = 6; n <= 200; ++n) {
        INFO("n = " << n);
        auto const pair = idx(n, 0.95);
        if (pair.first <= pair.second) {
            CHECK(pair.first == n - 1U - pair.second);
        }
    }
}

// Checks every n up to 1024 against a different way of computing the same
// interval: walking the binomial tail up from P(X = 0) = 2^-n, which cannot
// underflow there. The implementation starts at the mode instead and treats
// odd and even n differently, which the handful of fixed answers above does
// not pin down.
// NOLINTNEXTLINE
TEST_CASE("unit_compare_median_interval_indices_match_the_tail_walk") {
    auto reference = [](size_t n, double confidence) {
        auto const alphaHalf = (1.0 - confidence) / 2.0;
        auto p = std::pow(0.5, static_cast<double>(n));
        auto cumulative = 0.0;
        size_t k = 0;
        for (size_t i = 0; i < n; ++i) {
            if (i > 0U) {
                p = p * static_cast<double>(n - i + 1U) /
                    static_cast<double>(i);
            }
            if (cumulative + p > alphaHalf) {
                break;
            }
            cumulative += p;
            k = i + 1U;
        }
        if (0U == k) {
            return std::make_pair(size_t(1), size_t(0));
        }
        return std::make_pair(k - 1U, n - k);
    };

    for (double const confidence :
         {0.95, 0.99, nb::bonferroniConfidence(2), nb::bonferroniConfidence(5),
          nb::bonferroniConfidence(20)}) {
        for (size_t n = 0; n <= 1024; ++n) {
            INFO("n = " << n << ", confidence = " << confidence);
            CHECK(nb::medianIntervalIndices(n, confidence) ==
                  reference(n, confidence));
        }
    }

    // A 100% interval does not exist at any n, not even where the outermost
    // weights underflow.
    for (size_t const n : {size_t(6), size_t(1024), size_t(100000)}) {
        INFO("n = " << n);
        CHECK(nb::medianIntervalIndices(n, 1.0) ==
              std::make_pair(size_t(1), size_t(0)));
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_median_interval") {
    // 101 values from 5 to 15, median 10
    std::vector<double> values;
    for (int i = -50; i <= 50; ++i) {
        values.push_back(10.0 + static_cast<double>(i) / 10.0);
    }

    auto const ci = nb::medianInterval(values, 0.95);
    CHECK(ci.first <= 10.0);
    CHECK(ci.second >= 10.0);
    // an interval for the *median*, which is known far better than any single
    // measurement is: the data spans 10 wide, this is a small fraction of that
    CHECK(ci.second - ci.first < 3.0);

    // no resampling anywhere, so the same data gives the same interval always -
    // not merely because a seed was pinned
    CHECK(nb::medianInterval(values, 0.95) == ci);

    // more scattered data, wider interval - this is the whole job
    std::vector<double> scattered;
    for (int i = -50; i <= 50; ++i) {
        scattered.push_back(10.0 + static_cast<double>(i));
    }
    auto const wide = nb::medianInterval(scattered, 0.95);
    CHECK(wide.second - wide.first > ci.second - ci.first);

    // a stricter confidence is a wider interval
    auto const ci99 = nb::medianInterval(values, 0.99);
    CHECK(ci99.first <= ci.first);
    CHECK(ci99.second >= ci.second);

    // Data that does not vary has an interval of zero width, and that is the
    // correct answer rather than a failure: every order statistic is the same
    // number. It is also what a comparison of two operations too fast for the
    // clock produces, which is why compare() reports the tie count next to it.
    auto const flat =
        nb::medianInterval({5.0, 5.0, 5.0, 5.0, 5.0, 5.0, 5.0, 5.0}, 0.95);
    CHECK(flat.first == doctest::Approx(5.0));
    CHECK(flat.second == doctest::Approx(5.0));

    // One zero duration leaves only five usable pairs, too few for 95%.
    auto const ratios =
        nb::pairedLogRatios({2, 2, 2, 2, 2, 0}, {1, 1, 1, 1, 1, 1});
    REQUIRE(ratios.size() == 5U);
    CHECK(std::exp(nb::medianOf(ratios)) == doctest::Approx(2.0));
    // No interval means an unbounded one: a ratio anywhere in [0, infinity].
    auto unbounded = [](std::pair<double, double> const& interval) {
        return std::isinf(interval.first) && interval.first < 0.0 &&
               std::isinf(interval.second) && interval.second > 0.0;
    };
    auto const tooFew = nb::medianInterval(ratios, 0.95);
    CHECK(unbounded(tooFew));
    CHECK(unbounded(nb::medianInterval({}, 0.95)));
    auto const width = tooFew.second - tooFew.first;
    CHECK(nb::roundsForTargetWidth(6, width, 0.1, 2, 20) == 20U);
    CHECK(nb::roundsForTargetWidth(0, width, 0.1, 2, 20) == 0U);

    // the input is taken by value, so the caller's order is not disturbed
    std::vector<double> unsorted{3.0, 1.0, 2.0, 9.0, 5.0, 4.0, 8.0, 7.0};
    auto const copy = unsorted;
    ankerl::nanobench::doNotOptimizeAway(
        nb::medianInterval(unsorted, 0.95).first);
    CHECK(unsorted == copy);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_tied_rounds") {
    CHECK(nb::countTiedRounds({}) == 0U);
    CHECK(nb::countTiedRounds({1.0, -1.0, 2.0}) == 0U);
    CHECK(nb::countTiedRounds({0.0, 1.0, 0.0, -1.0}) == 2U);
    CHECK(nb::countTiedRounds({0.0, 0.0, 0.0}) == 3U);
    // -0.0 is the same time measured twice just as much as +0.0 is
    CHECK(nb::countTiedRounds({-0.0, 0.0}) == 2U);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_verdict_says_when_the_clock_ran_out") {
    // An interval of 1.00x .. 1.00x means one of two very different things, and
    // the reader cannot tell them apart from the numbers. Built directly rather
    // than measured, because ties need a clock too coarse for the operation and
    // that is not something a test can arrange.
    using Entry = ankerl::nanobench::CompareResult::Entry;
    ankerl::nanobench::Result const empty{ankerl::nanobench::Config{}};

    std::vector<Entry> tiedEntries;
    tiedEntries.emplace_back("a", empty, 1.0, 1.0, 1.0, size_t(0));
    tiedEntries.emplace_back("b", empty, 1.0, 1.0, 1.0, size_t(7));
    ankerl::nanobench::CompareResult const tied{std::move(tiedEntries), 52U};
    CHECK(tied[1].tiedRounds == 7U);

    std::ostringstream oss;
    oss << tied;
    INFO(oss.str());
    CHECK(
        oss.str().find("up to 7 of 52 rounds tied at the clock's resolution") !=
        std::string::npos);

    // and nothing about ties is said when there were none
    std::vector<Entry> cleanEntries;
    cleanEntries.emplace_back("a", empty, 1.0, 1.0, 1.0, size_t(0));
    cleanEntries.emplace_back("b", empty, 1.0, 1.0, 1.0, size_t(0));
    ankerl::nanobench::CompareResult const clean{std::move(cleanEntries), 52U};
    std::ostringstream quietOss;
    quietOss << clean;
    CHECK(quietOss.str().find("tied at the clock") == std::string::npos);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_reports_no_difference_for_identical_work") {
    // Both sides are the *same* closure over the same state, so any difference
    // found is the machine and not the code.
    //
    // Deliberately not asserting isSignificant() == false. A 95% interval is
    // wrong 5% of the time by construction; measured over 60 runs of exactly
    // this comparison the rate was 3.3%, which is the interval doing its job
    // rather than a bug. Asserting it here would buy a test that fails a few
    // times in a hundred - and a benchmark suite that cries wolf is how people
    // learn to ignore it. What is asserted instead is that the three numbers
    // the table reports are the ones these two Results give when put through
    // the paired statistics, which is exact, and that the ratio has not gone
    // somewhere absurd, which is loose on purpose.
    Work w;
    auto op = [&w] {
        w.step();
    };
    auto bench = quiet(32);
    auto const result = bench.compare("a", op, "b", op);

    INFO("speedup " << result[1].relative << " CI [" << result[1].relativeLow
                    << ", " << result[1].relativeHigh << "]");

    // Exact arithmetic against its own Result, rather than a bound on how
    // closely two timings of the same closure agree. The interval's width used
    // to be checked against a hardcoded 0.5, and that is a bound on the
    // machine: identical work measured 20% apart on a sanitizer runner, the
    // interval widened to 0.59 to say so, and the check failed the tool for
    // reporting honestly. Nothing derived from the round count would have
    // helped either - the count decides *which* order statistics bracket the
    // median, not how far apart the rounds themselves lie.
    auto const logRatios =
        nb::pairedLogRatios(result[0].result, result[1].result);
    auto const interval =
        nb::medianInterval(logRatios, nb::bonferroniConfidence(1U));
    CHECK(result[1].relative ==
          doctest::Approx(std::exp(nb::medianOf(logRatios))));
    CHECK(result[1].relativeLow == doctest::Approx(std::exp(interval.first)));
    CHECK(result[1].relativeHigh == doctest::Approx(std::exp(interval.second)));
    CHECK(result[1].relativeLow <= result[1].relative);
    CHECK(result[1].relativeHigh >= result[1].relative);

    // Loose, and one-sided in effect: two timings of the same closure landing
    // 20% apart is the machine, and a factor of two is not. Written as a pair
    // of bounds because doctest's Approx(1.0).epsilon(0.10) does not mean the
    // +-10% it reads as - it admits (0.8, 1.2222), since the tolerance is
    // scaled by 1 + max(|lhs|, |rhs|) - and that 1.20 run passed it.
    CHECK(result[1].relative > 0.5);
    CHECK(result[1].relative < 2.0);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_resolves_a_real_difference") {
    // The other half: a difference that is really there has to be found, with
    // the right sign and roughly the right size. Doing the work twice is the
    // least ambiguous thing to ask for.
    Work a;
    Work b;
    auto bench = quiet(32);
    auto const result = bench.compare(
        "once",
        [&] {
            a.step();
        },
        "eight times",
        [&] {
            for (int i = 0; i < 8; ++i) {
                b.step();
            }
        });

    INFO("speedup " << result[1].relative << " CI [" << result[1].relativeLow
                    << ", " << result[1].relativeHigh << "]");
    CHECK(result.isSignificant(1));
    // B does the work eight times over, so it is the slower one: the ratio is
    // below 1, and the whole interval is
    CHECK(result[1].relative < 1.0);
    CHECK(result[1].relativeHigh < 1.0);

    // Deliberately no assertion on *how much* slower. Eight times the
    // arithmetic is not eight times the time: the measuring loop and the
    // doNotOptimizeAway store are paid once per iteration either way, and how
    // far they dominate is a property of the machine. An earlier version
    // asserted a factor and failed on the 32 bit leg, which measured 0.95
    // where x86-64 measured 0.50 - both correct. What the feature promises is
    // the direction and that the interval resolved it, and that is what is
    // checked.
    CHECK(result[1].relative > 0.05);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_both_sides_run_the_same_iteration_count") {
    // Not a detail: what is compared is time per iteration, and an epoch
    // carries a fixed overhead that gets divided by that count. Different
    // counts amortize it differently, which biases the ratio systematically -
    // measured at 1.2% on 200us epochs - and no amount of pairing removes it.
    Work a;
    Work b;
    auto bench = quiet(8);
    auto const result = bench.compare(
        "fast",
        [&] {
            a.step();
        },
        "slow",
        [&] {
            b.step();
            b.step();
            b.step();
            b.step();
        });

    using M = ankerl::nanobench::Result::Measure;
    REQUIRE(result[0].result.size() == result[1].result.size());
    for (size_t i = 0; i < result[0].result.size(); ++i) {
        INFO("round " << i);
        CHECK(result[0].result.get(i, M::iterations) ==
              doctest::Approx(result[1].result.get(i, M::iterations)));
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_orders_the_epochs_abba") {
    // ABBA cancels a drift that is linear over the block, because the two A
    // positions and the two B positions then have the same mean time. Always
    // running A first would still interleave, and would still look fine in
    // every other assertion here, while quietly giving one side the
    // first-in-round position every single time.
    std::string calls;
    Work a;
    Work b;
    auto bench = quiet(8);
    auto const result = bench.compare(
        "a",
        [&] {
            calls += 'a';
            a.step();
        },
        "b",
        [&] {
            calls += 'b';
            b.step();
        });

    using M = ankerl::nanobench::Result::Measure;
    REQUIRE(result.rounds() == 8U);
    auto const iters =
        static_cast<size_t>(result[0].result.get(0, M::iterations));
    REQUIRE(iters > 0U);

    // calibration runs before any round, so the rounds are the tail: one epoch
    // per alternative each, one letter per call, exactly `iters` calls per
    // epoch
    auto const roundCalls = 2U * result.rounds() * iters;
    REQUIRE(calls.size() >= roundCalls);
    auto const tail = calls.substr(calls.size() - roundCalls);

    std::string order;
    for (size_t epoch = 0; epoch < 2U * result.rounds(); ++epoch) {
        auto const chunk = tail.substr(epoch * iters, iters);
        // an epoch is one operation called `iters` times, so the chunk is one
        // repeated letter
        REQUIRE(chunk.find_first_not_of(chunk[0]) == std::string::npos);
        order += chunk[0];
    }

    INFO("epoch order: " << order);
    // A block is one round per alternative - two rounds here, so four epochs -
    // and has to be a Latin square: each alternative in each position exactly
    // once. For two alternatives that is ABBA or its mirror, which is what puts
    // the two a's and the two b's at positions with the same mean.
    REQUIRE(order.size() % 4U == 0U);
    for (size_t block = 0; block * 4U < order.size(); ++block) {
        auto const chunk = order.substr(block * 4U, 4U);
        INFO("block " << block << ": " << chunk);
        CHECK((chunk == "abba" || chunk == "baab"));
    }

    // and over the whole run each side goes first exactly half the time
    size_t aFirst = 0;
    for (size_t round = 0; round < result.rounds(); ++round) {
        if ('a' == order[round * 2U]) {
            ++aFirst;
        }
    }
    CHECK(aFirst == result.rounds() / 2U);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_block_positions_are_symmetric_for_any_count") {
    // Over a block, every position difference between two alternatives has to
    // come with its negation, so that the median of a position effect is zero
    // and not only its mean. Checked on the ordering itself, for every count
    // of alternatives where the block is small enough to enumerate.
    for (size_t numOps = 1; numOps <= 8U; ++numOps) {
        INFO(numOps << " alternatives");
        auto const blockRounds = nb::compareBlockRounds(numOps);
        REQUIRE(blockRounds % numOps == 0U);
        // position[round][entry]: where each permutation entry runs
        std::vector<std::vector<size_t>> position(
            blockRounds, std::vector<size_t>(numOps, numOps));
        for (size_t round = 0; round < blockRounds; ++round) {
            for (size_t slot = 0; slot < numOps; ++slot) {
                auto const entry = nb::compareOrderIndex(numOps, round, slot);
                REQUIRE(entry < numOps);
                // every entry runs exactly once per round
                REQUIRE(position[round][entry] == numOps);
                position[round][entry] = slot;
            }
        }
        for (size_t x = 0; x < numOps; ++x) {
            for (size_t y = x + 1U; y < numOps; ++y) {
                INFO("entries " << x << " and " << y);
                std::vector<long> diffs;
                std::vector<long> negated;
                for (size_t round = 0; round < blockRounds; ++round) {
                    auto const diff = static_cast<long>(position[round][y]) -
                                      static_cast<long>(position[round][x]);
                    diffs.push_back(diff);
                    negated.push_back(-diff);
                }
                std::sort(diffs.begin(), diffs.end());
                std::sort(negated.begin(), negated.end());
                CHECK(diffs == negated);
            }
        }
    }
    // two alternatives need no mirror: ABBA is already symmetric
    CHECK(nb::compareBlockRounds(2) == 2U);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_three_alternatives_have_symmetric_positions") {
    // The ratio is the median of the per-round differences, so equal mean
    // positions are not enough. A cyclic square for three alternatives gives
    // position differences of +1, +1, -2 between two of them: mean zero, median
    // +1. A cost that depends on the position, e.g. a cold cache for whoever
    // goes first, would then land in the reported ratio. Each block must hold
    // every difference together with its negation.
    std::string calls;
    Work a;
    Work b;
    Work c;
    auto bench = quiet(12);
    auto const result = bench.compare(
        "a",
        [&] {
            calls += 'a';
            a.step();
        },
        "b",
        [&] {
            calls += 'b';
            b.step();
        },
        "c",
        [&] {
            calls += 'c';
            c.step();
        });

    using M = ankerl::nanobench::Result::Measure;
    // a block is the square and its mirror image, six rounds
    REQUIRE(result.rounds() == 12U);
    auto const iters =
        static_cast<size_t>(result[0].result.get(0, M::iterations));
    REQUIRE(iters > 0U);

    // calibration runs before any round, so the rounds are the tail
    auto const roundCalls = 3U * result.rounds() * iters;
    REQUIRE(calls.size() >= roundCalls);
    auto const tail = calls.substr(calls.size() - roundCalls);
    std::string order;
    for (size_t epoch = 0; epoch < 3U * result.rounds(); ++epoch) {
        auto const chunk = tail.substr(epoch * iters, iters);
        REQUIRE(chunk.find_first_not_of(chunk[0]) == std::string::npos);
        order += chunk[0];
    }
    INFO("epoch order: " << order);

    auto const roundsPerBlock = 6U;
    for (size_t block = 0; block * roundsPerBlock < result.rounds(); ++block) {
        INFO("block " << block);
        // The second half of the block is the first half with every round
        // reversed. Checked directly as well, because two independently
        // shuffled squares are symmetric half of the time by chance.
        for (size_t r = 0; r < 3U; ++r) {
            auto const first =
                order.substr((block * roundsPerBlock + r) * 3U, 3U);
            auto const mirror =
                order.substr((block * roundsPerBlock + r + 3U) * 3U, 3U);
            CHECK(std::string(first.rbegin(), first.rend()) == mirror);
        }
        // position of each alternative in each round of the block
        std::vector<std::vector<int>> positions(3);
        for (size_t r = 0; r < roundsPerBlock; ++r) {
            auto const round =
                order.substr((block * roundsPerBlock + r) * 3U, 3U);
            for (int pos = 0; pos < 3; ++pos) {
                auto const which =
                    static_cast<size_t>(round[static_cast<size_t>(pos)] - 'a');
                REQUIRE(which < 3U);
                positions[which].push_back(pos);
            }
        }
        for (size_t alt = 1; alt < 3U; ++alt) {
            INFO("alternative " << alt);
            REQUIRE(positions[alt].size() == roundsPerBlock);
            std::vector<int> diffs;
            std::vector<int> negated;
            for (size_t r = 0; r < roundsPerBlock; ++r) {
                diffs.push_back(positions[alt][r] - positions[0][r]);
                negated.push_back(positions[0][r] - positions[alt][r]);
            }
            std::sort(diffs.begin(), diffs.end());
            std::sort(negated.begin(), negated.end());
            CHECK(diffs == negated);
        }
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_more_than_two_alternatives") {
    // More than two alternatives: the first is the baseline and everything else
    // is measured against it, in the same rounds.
    Work a;
    Work b;
    Work c;
    Work d;
    // Two things this test learned the hard way, both on legs this machine
    // cannot reproduce:
    //
    // 40 rounds, not the default 11. Three comparisons means each interval is
    // built at 98.3% rather than 95%, and at 12 rounds that interval spans the
    // middle 75% of the paired data - three rounds of the machine misbehaving
    // are enough to make it straddle 1.0 and report a real difference as
    // unresolved. At 40 it spans 38%, which needs thirteen.
    //
    // And the alternatives are spread wide apart, rather than the 2x and 8x
    // this used to compare. The 32 bit leg measures these tiny operations with
    // an error approaching 2x - it reported doing the work *twice* as 1.02x,
    // i.e. marginally faster than doing it once - so an assertion that 2x is
    // resolvable is an assertion that leg cannot keep. Ordering assertions need
    // gaps wider than the noise, and 5x/25x clears it with room to spare.
    auto bench = quiet(40);
    auto const result = bench.compare(
        "baseline",
        [&] {
            a.step();
        },
        "same",
        [&] {
            b.step();
        },
        "five times",
        [&] {
            for (int i = 0; i < 5; ++i) {
                c.step();
            }
        },
        "twenty five times",
        [&] {
            for (int i = 0; i < 25; ++i) {
                d.step();
            }
        });

    REQUIRE(result.size() == 4U);
    CHECK(result[0].name == "baseline");
    CHECK(result[3].name == "twenty five times");

    // one comparison per alternative besides the baseline
    CHECK(result.comparisons() == 3U);

    // rounds come in blocks of two epochs per alternative: the square and its
    // mirror image
    CHECK(result.rounds() % 8U == 0U);
    for (size_t i = 0; i < result.size(); ++i) {
        INFO("entry " << i);
        CHECK(result[i].result.size() == result.rounds());
    }

    // the baseline is the reference, so it has no ratio and no interval of its
    // own
    CHECK(result[0].relative == doctest::Approx(1.0));
    CHECK(result[0].relativeLow == doctest::Approx(1.0));
    CHECK(result[0].relativeHigh == doctest::Approx(1.0));
    CHECK_FALSE(result.isSignificant(0));

    // doing the work more times is resolvably slower, and more times is slower
    // still
    INFO("five times " << result[2].relative << ", twenty five times "
                       << result[3].relative);
    CHECK(result.isSignificant(2));
    CHECK(result.isSignificant(3));
    CHECK(result[2].relative < 1.0);
    CHECK(result[3].relative < result[2].relative);

    // and the fastest is one of the two that do the least work
    auto const best = result.fastest();
    INFO("fastest is " << result[best].name);
    CHECK(best <= 1U);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_corrects_for_the_number_of_comparisons") {
    // Every alternative besides the baseline is another chance to be wrong at
    // 5%, so the intervals widen to keep the whole table at 95% rather than
    // each row separately. Checked on the order statistics directly, because
    // the effect on a measured interval is too small to assert without being
    // flaky.
    auto const single = nb::medianIntervalIndices(52, 0.95);
    auto const nine = nb::medianIntervalIndices(52, 1.0 - 0.05 / 9.0);
    CHECK(nine.first < single.first);
    CHECK(nine.second > single.second);

    // it costs surprisingly little - the binomial tail is steep, so correcting
    // for nine comparisons moves the interval by a few order statistics, not by
    // half the data
    CHECK(single.first - nine.first <= 5U);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_rounds_up_to_whole_blocks") {
    // A block is one round per alternative, so for two of them the round count
    // has to be a multiple of two. The default epochs() is 11, which is not: a
    // partial block gives one side the first position more often than the
    // other, which is the imbalance the ordering exists to remove.
    Work w;
    auto op = [&w] {
        w.step();
    };
    // rounded up to a whole block, which for two alternatives is two rounds
    CHECK(quiet(9).compare("a", op, "b", op).rounds() == 10U);
    CHECK(quiet(6).compare("a", op, "b", op).rounds() == 6U);
    // and raised until an interval is possible at all: five rounds cannot
    // support a 95% statement, so anything below six is lifted to it
    CHECK(quiet(4).compare("a", op, "b", op).rounds() == 6U);
    CHECK(quiet(1).compare("a", op, "b", op).rounds() == 6U);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_result_carries_both_measurements") {
    Work a;
    Work b;
    auto bench = quiet(12);
    auto const result = bench.compare(
        "left",
        [&] {
            a.step();
        },
        "right",
        [&] {
            b.step();
        });

    CHECK(result[0].name == "left");
    CHECK(result[1].name == "right");
    // rounds are rounded up to a whole number of ABBA blocks
    CHECK(result.rounds() == 12U);

    // both sides are also available as ordinary Results, for callers who want
    // their own arithmetic
    using M = ankerl::nanobench::Result::Measure;
    CHECK(result[0].result.size() == 12U);
    CHECK(result[1].result.size() == 12U);
    CHECK(result[0].result.median(M::elapsed) > 0.0);
    CHECK(result[1].result.median(M::elapsed) > 0.0);
    CHECK(result[0].result.config().mBenchmarkName == "left");
    CHECK(result[1].result.config().mBenchmarkName == "right");

    // compare() reports its own verdict and does not append to the ordinary
    // results, which belong to run()
    CHECK(bench.results().empty());
}

// An op that changes the bench must not change the configuration the results
// carry, whether warmup, the pilot or the second stage is the first to run it.
// NOLINTNEXTLINE
TEST_CASE("unit_compare_keeps_the_config_it_was_called_with") {
    for (uint64_t const warmup : {UINT64_C(0), UINT64_C(1)}) {
        INFO("warmup = " << warmup);
        auto bench = quiet(6);
        bench.warmup(warmup)
            .epochIterations(1)
            .targetIntervalWidth(0.1)
            .maxEpochs(6);

        auto const result = bench.compare(
            "left",
            [&] {
                bench.batch(2);
            },
            "right", [] {});

        CHECK(bench.batch() == doctest::Approx(2.0));
        CHECK(result[0].result.config().mBatch == doctest::Approx(1.0));
        CHECK(result[1].result.config().mBatch == doctest::Approx(1.0));
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_writes_a_verdict_to_the_output_stream") {
    Work a;
    Work b;
    std::ostringstream oss;
    ankerl::nanobench::Bench bench;
    bench.output(&oss).epochs(12).performanceCounters(false).minEpochTime(
        std::chrono::microseconds(200));
    auto const result = bench.compare(
        "alpha",
        [&] {
            a.step();
        },
        "beta",
        [&] {
            b.step();
        });

    auto const text = oss.str();
    INFO(text);
    CHECK(text.find("`alpha`") != std::string::npos);
    CHECK(text.find("`beta`") != std::string::npos);
    CHECK(text.find("95% CI") != std::string::npos);
    CHECK(text.find("12 paired rounds") != std::string::npos);
    // the absolute numbers of each side, not only the ratio between them: a
    // ratio with no scale next to it cannot be told from the same ratio on a
    // completely different scale, and an unstable side is invisible
    CHECK(text.find("Summary") != std::string::npos);
    CHECK(text.find("ns/op") != std::string::npos);
    CHECK(text.find("err%") != std::string::npos);
    CHECK(text.find("relative") != std::string::npos);
    CHECK(text.find("95% CI") != std::string::npos);

    // the same verdict is available through the stream operator
    std::ostringstream direct;
    direct << result;
    CHECK(direct.str().find("`beta`") != std::string::npos);

    // and output(nullptr) really writes nothing
    std::ostringstream silent;
    ankerl::nanobench::Bench quietBench;
    quietBench.output(&silent)
        .output(nullptr)
        .epochs(12)
        .performanceCounters(false)
        .minEpochTime(std::chrono::microseconds(200));
    quietBench.compare(
        "x",
        [&] {
            a.step();
        },
        "y",
        [&] {
            b.step();
        });
    CHECK(silent.str().empty());
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_names_a_backtick_safely") {
    // same escaping rule as the markdown table: a benchmark name is written as
    // code
    Work a;
    Work b;
    std::ostringstream oss;
    ankerl::nanobench::Bench bench;
    bench.output(&oss).epochs(4).performanceCounters(false).minEpochTime(
        std::chrono::microseconds(200));
    bench.compare(
        "a`b",
        [&] {
            a.step();
        },
        "plain",
        [&] {
            b.step();
        });
    CHECK(oss.str().find("`a``b`") != std::string::npos);
}

// The tests below are regressions. Each one covers a bug that was in compare()
// as first written, and each one goes red if that bug is put back.

// NOLINTNEXTLINE
TEST_CASE("unit_compare_honors_epoch_iterations") {
    // An exact epochIterations() overrides any calculated count in a normal
    // run, in every state of the iteration logic. compare() calibrated its own
    // count and ignored the setting entirely, so this asked for 3 and got
    // whatever filled an epoch - a number some four orders of magnitude larger.
    Work a;
    Work b;
    auto bench = quiet(8);
    bench.epochIterations(3);
    auto const result = bench.compare(
        "a",
        [&] {
            a.step();
        },
        "b",
        [&] {
            b.step();
        });

    // Result stores the iteration count of every epoch it measured.
    for (size_t i = 0; i < result.size(); ++i) {
        auto const& r = result[i].result;
        REQUIRE(r.size() > 0U);
        for (size_t epoch = 0; epoch < r.size(); ++epoch) {
            CHECK(
                r.get(epoch, ankerl::nanobench::Result::Measure::iterations) ==
                doctest::Approx(3.0));
        }
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_min_epoch_time_wins_over_max") {
    // When the two bounds conflict the minimum wins - that is the rule run()
    // has always followed. compare() clamped in the other order, so a minimum
    // above the maximum silently produced the *maximum*, i.e. epochs orders of
    // magnitude shorter than asked for.
    //
    // A one-sided bound on elapsed time, deliberately loose: getting this wrong
    // moves the runtime by orders of magnitude, so there is nothing to gain by
    // being tight and a flaky leg to lose.
    Work a;
    Work b;
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .epochs(2)
        .performanceCounters(false)
        .minEpochTime(std::chrono::milliseconds(20))
        .maxEpochTime(std::chrono::microseconds(1));

    auto const before = std::chrono::steady_clock::now();
    bench.compare(
        "a",
        [&] {
            a.step();
        },
        "b",
        [&] {
            b.step();
        });
    auto const elapsed = std::chrono::steady_clock::now() - before;

    // 2 rounds x 2 alternatives x 20ms = 80ms if the minimum wins. If the
    // maximum wins instead this finishes in well under a millisecond.
    CHECK(elapsed >= std::chrono::milliseconds(40));
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_honors_hide_column") {
    // hideColumn() applies to a comparison table too. The compare table built
    // its columns directly instead of going through the visibility check, so
    // hideColumn() was silently inert there.
    Work a;
    Work b;
    std::ostringstream oss;
    ankerl::nanobench::Bench bench;
    bench.output(&oss)
        .epochs(4)
        .performanceCounters(false)
        .minEpochTime(std::chrono::microseconds(200))
        .hideColumn(ankerl::nanobench::Column::error);
    bench.compare(
        "a",
        [&] {
            a.step();
        },
        "b",
        [&] {
            b.step();
        });

    CHECK(oss.str().find("err%") == std::string::npos);
    // the columns that were not hidden are still there
    CHECK(oss.str().find("relative") != std::string::npos);
    CHECK(oss.str().find("total") != std::string::npos);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_leaves_the_stream_ready_for_a_table") {
    // The header of an ordinary table is only written when the table's shape
    // changes, and that state lives on the output stream. compare() writes its
    // own header without touching that state, so a run() afterwards compared
    // against a shape it had never written and streamed its rows with no header
    // at all - directly under the comparison, where they read as part of it.
    Work a;
    Work b;
    std::ostringstream oss;
    ankerl::nanobench::Bench bench;
    bench.output(&oss).epochs(4).performanceCounters(false).minEpochTime(
        std::chrono::microseconds(200));

    // a run() first, so the stream remembers that shape
    bench.run("before", [&] {
        a.step();
    });

    bench.compare(
        "x",
        [&] {
            a.step();
        },
        "y",
        [&] {
            b.step();
        });
    auto const afterComparison = oss.str().size();
    bench.run("after", [&] {
        b.step();
    });

    // the second run() must have written a header of its own
    auto const tail = oss.str().substr(afterComparison);
    CHECK(tail.find("ns/op") != std::string::npos);
    CHECK(tail.find("`after`") != std::string::npos);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_honors_clock_resolution_multiple") {
    // The epoch length is clockResolution() * clockResolutionMultiple(), then
    // clamped into [minEpochTime, maxEpochTime]. compare() calibrated from the
    // bounds alone and never consulted the multiple, which is only harmless
    // while minEpochTime binds - i.e. on every platform whose clock is good.
    // On a coarse-clock platform it is the multiple that sets the epoch, and
    // ignoring it makes every epoch far too short to measure anything.
    //
    // Iteration counts rather than times: the multiple is what turns the clock
    // resolution into the target, so raising it by 10000x has to raise the
    // calibrated count too. A loose one-sided bound, for the usual reason.
    auto countFor = [](size_t multiple) {
        Work a;
        Work b;
        ankerl::nanobench::Bench bench;
        bench.output(nullptr)
            .epochs(2)
            .performanceCounters(false)
            .minEpochTime(std::chrono::nanoseconds(1))
            .maxEpochTime(std::chrono::milliseconds(500))
            .clockResolutionMultiple(multiple);
        auto const result = bench.compare(
            "a",
            [&] {
                a.step();
            },
            "b",
            [&] {
                b.step();
            });
        return result[0].result.get(
            0, ankerl::nanobench::Result::Measure::iterations);
    };

    CHECK(countFor(10000) > countFor(1) * 10.0);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_keeps_the_fast_alternative_measurable") {
    // Every alternative runs the same count, and that count is the one that
    // fills an epoch for the *slowest* of them. So the fastest alternative's
    // epoch is shorter than the target by however much faster it is, and
    // nothing bounds that: compare a 1ns operation against a 250ns one and the
    // fast side gets a two-hundred-and-fiftieth of an epoch. Everywhere else in
    // the library an epoch is sized so it cannot fall below what the clock can
    // resolve, and here it is raised until the fastest alternative clears
    // clockResolution() * clockResolutionMultiple() - the same quantity the
    // ordinary epoch length is built from.
    Work a;
    Work b;
    ankerl::nanobench::Bench bench;
    bench.output(nullptr).epochs(6).performanceCounters(false).minEpochTime(
        std::chrono::microseconds(100));
    auto const result = bench.compare(
        "one step",
        [&] {
            a.step();
        },
        "sixty four steps",
        [&] {
            for (int i = 0; i < 64; ++i) {
                b.step();
            }
        });

    using M = ankerl::nanobench::Result::Measure;
    auto const& fast = result[0].result;
    REQUIRE(fast.size() > 0U);

    // The spread has to be real for this to be asking anything: if the compiler
    // folded the loop away, both sides would fill an epoch with the same count
    // and the assertion below would hold for the wrong reason. A loose bound -
    // the work is 64x, and what matters is only that it is not 1x.
    INFO("fast " << fast.median(M::elapsed) << "s/op, slow "
                 << result[1].result.median(M::elapsed) << "s/op");
    REQUIRE(result[1].result.median(M::elapsed) >
            fast.median(M::elapsed) * 10.0);

    // clockResolution() is measured on the machine rather than configured, and
    // lives on the implementation side of the header; the mustache tag is how a
    // test gets at it. It is in seconds, as every rendered duration is.
    std::ostringstream oss;
    ankerl::nanobench::render("{{clockResolution}}", {fast}, oss);
    auto const measurable =
        std::stod(oss.str()) *
        static_cast<double>(bench.clockResolutionMultiple());

    // elapsed is stored per iteration, so an epoch is that times the count.
    auto const epoch = fast.median(M::elapsed) * fast.get(0, M::iterations);
    INFO("fast epoch " << epoch << "s, measurable from " << measurable << "s");

    // Half of it, deliberately: the count is calibrated before the rounds are
    // run and the machine is entitled to differ between the two. Without the
    // floor this epoch is the target divided by the spread - a few microseconds
    // against a measurability bound of some tens - so there is no need to be
    // tight about it.
    CHECK(epoch > measurable * 0.5);
}

// NOLINTNEXTLINE
TEST_CASE(
    "unit_compare_does_not_stretch_the_slow_alternative_past_the_maximum") {
    // The other side of that floor. Raising the shared count stretches the
    // slowest alternative's epoch by the same factor the fastest one was raised
    // by, so a wide enough spread would push it arbitrarily far past
    // maxEpochTime - which is the property that made the smallest count the
    // choice in the first place. The two cannot both hold once the spread is
    // wide enough, and this is which one gives way.
    Work a;
    Work b;
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .epochs(6)
        .performanceCounters(false)
        .minEpochTime(std::chrono::microseconds(50))
        .maxEpochTime(std::chrono::milliseconds(1));
    //
    // The slow alternative goes first here on purpose. Both counts are picked
    // by walking the alternatives, and a walk that keeps the last one it saw
    // instead of the smallest gives the same answer whenever the slowest is
    // last - which it is in every other test in this file.
    auto const result = bench.compare(
        "a thousand steps",
        [&] {
            for (int i = 0; i < 1000; ++i) {
                b.step();
            }
        },
        "one step",
        [&] {
            a.step();
        });

    using M = ankerl::nanobench::Result::Measure;
    auto const& slow = result[0].result;
    REQUIRE(slow.size() > 0U);
    auto const epoch = slow.median(M::elapsed) * slow.get(0, M::iterations);

    // A loose one-sided bound, for the usual reason: an uncapped floor would
    // ask this side for some twenty times its maximum, so nothing is gained by
    // being tight and a flaky leg is lost. Six times rather than three,
    // because three was not loose enough: the count is calibrated before the
    // rounds are run, and this epoch came out at 3.7ms on a four core cloud VM
    // under three times oversubscription - the machine slowing down between
    // the two, with nothing wrong. An uncapped floor gives this side the spread
    // times the clock's measurable epoch, which is tens of milliseconds.
    INFO("slow epoch " << epoch << "s, maximum 0.001s");
    CHECK(epoch < 0.006);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_calibration_is_not_fooled_by_one_slow_reading") {
    // Calibration grows the iteration count in steps of up to 10x and stops at
    // the first count whose measurement reaches the target. One interrupted
    // reading therefore ends the search an order of magnitude early, and since
    // every alternative shares the count, every epoch of the comparison comes
    // out that much shorter than it was asked to be.
    //
    // This is what took an Alpine leg red: an operation whose 11111 iterations
    // take 14us returned 11111 against a 100us target, because one attempt was
    // preempted for 86us on a shared runner. Here the interruption is a fixed
    // call rather than a fixed time, so the same thing happens on any machine:
    // one call in the middle of the growth loop sleeps for a millisecond, which
    // is five times the target and dwarfs everything the loop has measured.
    //
    // Both sides are the same code, and only one of them is ever interrupted.
    // Anything else makes this a comparison of two different operations, and a
    // short epoch then says nothing about calibration: the shared count is the
    // *slowest* alternative's - see compareIterations() - so a faster one gets
    // an epoch shorter in proportion to how much faster it is, by design, and
    // bounded below only by the floor the test below is about. The clean side
    // used to be a plain Work, and the never-taken hiccup branch here is not
    // free: 3.04ns against 1.01ns per call on a four core cloud VM, against
    // 1.00x on a fast desktop. The plain side's epochs then came out at a
    // third of the target, and this test went red for it four times on CI -
    // always on the plain side, at 6.7e-05 against the old bound, while the
    // interrupted side it is actually about passed every time.
    //
    // clockResolutionMultiple(1) takes the measurability floor out of the way,
    // so that what is measured here is the calibrated count and nothing else.
    // The floor is keyed to that multiple, and at the default 1000 it lifts a
    // count this badly short back up to about a tenth of a healthy one - which
    // is the same order as the bound below, and it is set by the machine's
    // clock rather than by anything this test controls. With it out of the way
    // the two outcomes are 1.3e-06 to 3.6e-06 for a believed interruption
    // against 1.3e-04 to 5.9e-04 for a healthy calibration, measured over 60
    // runs of each on a four core cloud VM, and the bound below has clear air
    // on both sides. The floor has its own test underneath this one.
    WorkWithOneHiccup a(500);
    WorkWithOneHiccup b(0);
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .epochs(6)
        .performanceCounters(false)
        .clockResolutionMultiple(1)
        .minEpochTime(std::chrono::microseconds(200));
    auto const result = bench.compare(
        "hiccup while calibrating",
        [&] {
            a.step();
        },
        "plain",
        [&] {
            b.step();
        });

    // Both epochs are collected before either is checked, so that a failure
    // reports the pair. Reporting from inside the loop is what left the four
    // CI failures above unexplained for as long as they were: doctest scopes
    // INFO to the loop body, so the log carried the epoch that failed and not
    // the one that would have said whether the count was short for both sides
    // or only for one - which is the whole difference between calibration
    // stopping early and the two sides not running the same work.
    using M = ankerl::nanobench::Result::Measure;
    std::vector<double> epochs;
    for (size_t i = 0; i < result.size(); ++i) {
        auto const& r = result[i].result;
        REQUIRE(r.size() > 0U);
        epochs.push_back(r.median(M::elapsed) * r.get(0, M::iterations));
    }
    REQUIRE(epochs.size() == 2U);
    INFO("epochs " << epochs[0] << "s (" << result[0].name << ") and "
                   << epochs[1] << "s (" << result[1].name
                   << "), asked for 0.0002s");
    for (auto const epoch : epochs) {
        // A tenth of what was asked for, which is loose against the machine
        // and tight against the bug: believing the interrupted reading ends
        // calibration at 1111 iterations instead of some hundreds of
        // thousands, which is the 1.3e-06 to 3.6e-06 above - an order of
        // magnitude under this, rather than the twenty percent that half the
        // target left room for. Tighter buys nothing and costs a leg, because
        // the count is calibrated before the rounds are run and a machine that
        // speeds up in between shortens every epoch by the same factor with
        // nothing wrong: at half the target, and with both sides finally equal,
        // an epoch of 8.5e-05 still turned up here.
        CHECK(epoch > 0.00002);
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_the_floor_is_the_clock_rather_than_the_epoch") {
    // What the floor is measured against is the whole of its design. Raising
    // the count until the fastest alternative fills a whole *epoch* would also
    // keep it measurable - that is the other option this could have been - but
    // it costs the slowest alternative an epoch stretched by the full spread,
    // for a comparison that was already measurable. Keying it to the clock is
    // what makes it cost nothing wherever the clock is good.
    //
    // clockResolutionMultiple(1) is how that is asked as a question: the floor
    // is then a single clock tick, far below anything a benchmark runs for, so
    // it must not bind at all and the shared count must come out as the
    // ordinary one - the count that fills an epoch for the slowest alternative.
    Work a;
    Work b;
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .epochs(6)
        .performanceCounters(false)
        .minEpochTime(std::chrono::microseconds(200))
        .clockResolutionMultiple(1);
    auto const result = bench.compare(
        "one step",
        [&] {
            a.step();
        },
        "thirty two steps",
        [&] {
            for (int i = 0; i < 32; ++i) {
                b.step();
            }
        });

    using M = ankerl::nanobench::Result::Measure;
    auto const& slow = result[1].result;
    REQUIRE(slow.size() > 0U);
    auto const epoch = slow.median(M::elapsed) * slow.get(0, M::iterations);
    INFO("slow epoch " << epoch << "s, asked for 0.0002s");

    // Both bounds are loose, and each catches a different way of getting this
    // wrong. Too long is the floor keyed to the epoch rather than the clock,
    // which would give this side 32 epochs instead of one. Too short is a floor
    // allowed to lower the count rather than only raise it, which would leave
    // every alternative running for a clock tick and nothing honoring
    // minEpochTime at all.
    //
    // Both are an order of magnitude away from what they catch, for the reason
    // the test above spells out: this epoch is calibrated before the rounds
    // are run, and a machine that changes speed in between moves it by a
    // factor without anything being wrong - 6.9e-05 turned up here against the
    // old 1e-04. Keying the floor to the epoch gives 32 epochs, i.e. 6ms; a
    // floor that lowered the count gives a single clock tick, i.e. tens of
    // nanoseconds. Neither is anywhere near these.
    CHECK(epoch < 0.002);
    CHECK(epoch > 0.00002);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_epochs_of_no_length_at_all") {
    // Both bounds at zero leave the epoch no length at all, and the counts
    // above are scaled by dividing by it. A division by zero in a double is an
    // infinity rather than a crash, and the answer that comes out of it happens
    // to be the right one anyway - so this is red on the sanitizer legs only,
    // where float-divide-by-zero is an error, and green everywhere else. That
    // is the same trap a 0/0 in BigO fell into.
    //
    // What comes out is minEpochIterations: calibration starts there and an
    // epoch of no length is filled before it can grow.
    Work a;
    Work b;
    ankerl::nanobench::Bench bench;
    bench.output(nullptr)
        .epochs(6)
        .performanceCounters(false)
        .minEpochTime(std::chrono::nanoseconds(0))
        .maxEpochTime(std::chrono::nanoseconds(0))
        .minEpochIterations(5);
    auto const result = bench.compare(
        "a",
        [&] {
            a.step();
        },
        "b",
        [&] {
            b.step();
        });

    using M = ankerl::nanobench::Result::Measure;
    REQUIRE(result.size() == 2U);
    for (size_t i = 0; i < result.size(); ++i) {
        auto const& r = result[i].result;
        REQUIRE(r.size() > 0U);
        for (size_t epoch = 0; epoch < r.size(); ++epoch) {
            INFO("entry " << i << ", epoch " << epoch);
            CHECK(r.get(epoch, M::iterations) == doctest::Approx(5.0));
        }
    }
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_resolves_a_two_fold_difference") {
    // The question a comparison exists to answer: is a 2x difference resolved,
    // and reported as a 2x difference?
    //
    // unit_compare_more_than_two_alternatives used to ask this with one step
    // against two, and the 32 bit leg answered 1.02x - no difference at all.
    // The reason is not that the leg cannot resolve 2x; it is that one step
    // against two is not a 2x difference in wall time there. Each iteration
    // carries a fixed cost - the loop, the doNotOptimizeAway barrier - and
    // where that cost is comparable to one step, (fixed + 1) against
    // (fixed + 2) is nowhere near double.
    //
    // So the work is amortized instead, over 32 steps against 64. The fixed
    // cost is divided by thirty-two, and what is being tested is the
    // statistics rather than the platform's ability to time a single multiply.
    //
    // Both sides are the same closure type, so they run through one and the
    // same instantiation of the measuring loop, with the count as data. They
    // used to be two lambdas with constant counts, and clang -O3 unrolled the
    // twenty steps completely while keeping the forty as a loop. Two different
    // pieces of machine code are not a 2x difference either: idle both ran
    // ~1ns a step, but with a busy hyperthread sibling the unrolled one took
    // 55ns a call against the loop's 42ns. A comparison then reported twenty
    // steps as 1.3x *faster* than forty, with a tight interval, on every
    // overloaded run and on shared CI runners now and then. The counts divide
    // by the usual unroll factors, so neither side runs a remainder loop.
    //
    // And the chain stays in a register, through Work::steps(). With step() the
    // state went to memory and back every time, and on Intel Xeon runners that
    // round trip ran either 0.77ns or 2.3ns a step, the speed picked per epoch.
    // Thirty-two steps came out at 24.6ns or 73.7ns a call, while sixty-four
    // sat at 50ns - so a round could put the shorter loop at 1.5x the longer
    // one, and a run of such rounds reported 1.18x with an interval straddling
    // 1.0. Over 9000 comparisons on fifteen runners the memory chain failed
    // this test's assertions 10 times, all on Intel; 4500 with the register
    // chain never did.
    auto const steps = [](Work& work ANKERL_NANOBENCH(LIFETIMEBOUND),
                          uint64_t count) {
        return [&work, count] {
            work.steps(count);
        };
    };
    Work a;
    Work b;
    auto const result = quiet(52).compare("thirty-two steps", steps(a, 32),
                                          "sixty-four steps", steps(b, 64));

    INFO("relative " << result[1].relative << ", CI [" << result[1].relativeLow
                     << " .. " << result[1].relativeHigh << "]");

    // resolved: the whole interval sits below the baseline, so the measurement
    // separated them rather than merely ranking them
    CHECK(result.isSignificant(1));
    CHECK(result[1].relativeHigh < 1.0);

    // and it is the difference that is really there. The fixed cost per call
    // pushes the ratio up from 0.5 on legs where it is large, and nothing
    // pushes it down, so the upper bound stays loose and the lower one is
    // tight enough to reject a ratio reported as its square (0.25).
    CHECK(result[1].relative < 0.8);
    CHECK(result[1].relative > 0.35);
}

// NOLINTNEXTLINE
TEST_CASE("unit_compare_fastest_is_a_selection_over_the_medians") {
    // CompareResult is constructible, so this can be asked directly instead of
    // through a comparison that has to be lucky enough to order things a given
    // way. Which is the point: a search over entries goes wrong in different
    // directions depending on *where* the answer sits, and one arrangement
    // cannot show them all. Starting after the first entry only misses a
    // winner at index 1; walking backwards off the end only misses one that is
    // not reached first; never entering the loop at all only misses one that
    // is not at index 0.
    size_t const rounds = 8;
    auto measured = [&](char const* name, int workPerOp) {
        auto bench = quiet(rounds);
        Work w;
        bench.run(name, [&] {
            for (int i = 0; i < workPerOp; ++i) {
                w.step();
            }
        });
        return bench.results().front();
    };
    auto const swift = measured("swift", 1);
    auto const middling = measured("middling", 8);
    auto const sluggish = measured("sluggish", 64);

    using ankerl::nanobench::CompareResult;
    auto arrange = [&](std::vector<ankerl::nanobench::Result> const& results) {
        std::vector<CompareResult::Entry> entries;
        for (size_t i = 0; i < results.size(); ++i) {
            entries.emplace_back("e", results[i], 1.0, 1.0, 1.0, 0U);
        }
        return CompareResult(std::move(entries), rounds);
    };

    CHECK(arrange({swift, middling, sluggish}).fastest() == 0U);
    CHECK(arrange({middling, swift, sluggish}).fastest() == 1U);
    CHECK(arrange({middling, sluggish, swift}).fastest() == 2U);

    // Two entries that measured the same thing tie exactly, because they are
    // the same Result. The first of them wins - a tie is not a reason to
    // prefer the later one, and "less than" is what makes that so.
    CHECK(arrange({sluggish, swift, swift}).fastest() == 1U);

    // and nothing to choose from is entry 0, not an out of range index
    CHECK(arrange({}).fastest() == 0U);
}

// roundsForTargetWidth() is what turns "I want the ratio this precisely" into a
// number of rounds. Pure, so it can be checked against arithmetic instead of
// against a benchmark that would have to be noisy to exercise it.
TEST_CASE("unit_compare_rounds_for_target_width") {
    // A sign-test interval narrows as 1/sqrt(n), so reaching half the width
    // costs four times the rounds. 12 pilot rounds at width 0.4, asking 0.2:
    // 12 * 4 = 48, already a whole number of blocks.
    CHECK(nb::roundsForTargetWidth(12, 0.4, 0.2, 2, 1000) == 48);
    // a quarter of the width is sixteen times the rounds
    CHECK(nb::roundsForTargetWidth(12, 0.4, 0.1, 2, 1000) == 192);

    // Already good enough asks for nothing more, and never for less than was
    // already run: the second stage must not be shorter than the pilot.
    CHECK(nb::roundsForTargetWidth(12, 0.1, 0.2, 2, 1000) == 12);
    CHECK(nb::roundsForTargetWidth(12, 0.2, 0.2, 2, 1000) == 12);

    // Only 33 complete blocks of three fit within a cap of 100.
    CHECK(nb::roundsForTargetWidth(12, 1.0, 0.001, 3, 100) == 99);
    CHECK(nb::roundsForTargetWidth(12, 1.0, 0.001, 3, 99) == 99);
    CHECK(nb::roundsForTargetWidth(12, 1.0, 0.001, 3, 100) % 3 == 0);

    // On 64-bit platforms the largest even count rounds to 2^64 as a double.
    CHECK(nb::roundsForTargetWidth(12, 1.0, 1e-10, 2, SIZE_MAX) ==
          SIZE_MAX - 1);

    // A cap below the pilot count, including zero, leaves that count as the
    // minimum.
    CHECK(nb::roundsForTargetWidth(12, 1.0, 0.001, 3, 5) == 12);
    CHECK(nb::roundsForTargetWidth(12, 0.1, 0.2, 2, 5) == 12);
    CHECK(nb::roundsForTargetWidth(12, 1.0, 0.001, 2, 0) == 12);

    // Every alternative is measured the same number of times, so a count that
    // is not a whole number of blocks is rounded up to one.
    CHECK(nb::roundsForTargetWidth(10, 0.3, 0.2, 4, 1000) % 4 == 0);
    CHECK(nb::roundsForTargetWidth(10, 0.3, 0.2, 4, 1000) >= 22);

    // 10 * (3 / 2)^2 is 22.5 rounds with two alternatives.
    CHECK(nb::roundsForTargetWidth(10, 3.0, 2.0, 2, 100) == 24);

    // A pilot where every round measured the same thing has a width of zero,
    // which must ask for the minimum rather than divide by it.
    CHECK(nb::roundsForTargetWidth(12, 0.0, 0.2, 2, 1000) == 12);
    // and a target of zero is the disabled case, which never reaches here but
    // must not misbehave if it does
    CHECK(nb::roundsForTargetWidth(12, 0.4, 0.0, 2, 1000) == 12);
}

TEST_CASE(
    "unit_compare_target_width_runs_longer_and_reports_only_the_second_stage") {
    auto out = std::ostringstream();
    auto bench = ankerl::nanobench::Bench();
    // A target no real machine reaches, so the answer is the cap and the test
    // does not depend on how quiet this one happens to be. Asking for something
    // achievable would sometimes be met by the pilot itself - two identical
    // operations measured paired can already be very tight - and the test would
    // then be checking the weather.
    bench.title("target width")
        .output(&out)
        .epochs(6)
        .targetIntervalWidth(1e-9)
        .maxEpochs(60);

    auto work = Work();
    auto const cmp = bench.compare(
        "a",
        [&] {
            work.step();
        },
        "b",
        [&] {
            work.step();
        });

    // The pilot asked for more than epochs(), and the cap is what stops it.
    CHECK(cmp.rounds() == 60);

    // And the pilot's measurements are not in the result: each alternative was
    // measured exactly once per reported round. If the pilot leaked in, this
    // would be rounds() + 6, and the interval would be built partly from the
    // data that chose its own sample size.
    CHECK(cmp[0].result.size() == cmp.rounds());
    CHECK(cmp[1].result.size() == cmp.rounds());
}

TEST_CASE("unit_compare_target_width_is_off_by_default") {
    auto out = std::ostringstream();
    auto bench = ankerl::nanobench::Bench();
    bench.title("no target").output(&out).epochs(8);
    CHECK(bench.targetIntervalWidth() <= 0.0);

    auto work = Work();
    auto const cmp = bench.compare(
        "a",
        [&] {
            work.step();
        },
        "b",
        [&] {
            work.step();
        });
    // exactly what epochs() asked for, as before this option existed
    CHECK(cmp.rounds() == 8);
    CHECK(cmp[0].result.size() == 8);
}

// render() for a comparison. Without it a CompareResult could only be read by a
// human out of the printed table: the existing templates take a Bench or a
// vector<Result>, and neither carries a ratio or its interval.
TEST_CASE("unit_compare_render_csv") {
    auto out = std::ostringstream();
    auto bench = ankerl::nanobench::Bench();
    bench.title("rendered").output(nullptr).epochs(8);

    auto work = Work();
    auto const cmp = bench.compare(
        "base",
        [&] {
            work.step();
        },
        "cand",
        [&] {
            work.step();
        });

    ankerl::nanobench::render(ankerl::nanobench::templates::compareCsv(), cmp,
                              out);
    auto const csv = out.str();

    // header, then one row per alternative
    auto lines = std::vector<std::string>();
    auto stream = std::istringstream(csv);
    auto line = std::string();
    while (std::getline(stream, line)) {
        lines.push_back(line);
    }
    REQUIRE(lines.size() == 3);
    CHECK(lines[0].find("\"relative low\"") != std::string::npos);
    CHECK(lines[1].find("\"rendered\";\"base\"") == 0);
    CHECK(lines[2].find("\"rendered\";\"cand\"") == 0);

    // The baseline's own row is the degenerate comparison: exactly 1, with an
    // interval of zero width. Printing it keeps every alternative on a row.
    CHECK(lines[1].find(";1;1;1;") != std::string::npos);
}

TEST_CASE("unit_compare_render_tags_and_sections") {
    auto bench = ankerl::nanobench::Bench();
    bench.title("tags").output(nullptr).epochs(8);
    auto work = Work();
    auto const cmp = bench.compare(
        "base",
        [&] {
            work.step();
        },
        "cand",
        [&] {
            work.step();
        });

    // The experiment-wide tags work outside the section, which is what lets a
    // header line carry them.
    auto out = std::ostringstream();
    ankerl::nanobench::render("{{rounds}}|{{comparisons}}|{{title}}", cmp, out);
    CHECK(out.str() == "8|1|tags");

    // Inside it, the comparison tags and the result tags share one namespace,
    // so a template can mix them without knowing which is which.
    out.str("");
    ankerl::nanobench::render(
        "{{#alternative}}{{name}}={{relative}},{{/alternative}}", cmp, out);
    CHECK(out.str().find("base=1,") == 0);
    CHECK(out.str().find("cand=") != std::string::npos);

    // A result tag inside the section reaches that alternative's measurements.
    out.str("");
    ankerl::nanobench::render(
        "{{#alternative}}{{median(elapsed)}};{{/alternative}}", cmp, out);
    // one local, not two temporaries: begin() and end() of separate out.str()
    // calls point into different strings
    auto const medians = out.str();
    CHECK(std::count(medians.begin(), medians.end(), ';') == 2);

    // and an unknown one is an error rather than silence
    out.str("");
    CHECK_THROWS(ankerl::nanobench::render("{{nonesuch}}", cmp, out));
    CHECK_THROWS(ankerl::nanobench::render(
        "{{#nosuchsection}}x{{/nosuchsection}}", cmp, out));
}
