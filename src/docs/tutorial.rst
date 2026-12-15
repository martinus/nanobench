Installation
============

Direct Inclusion
----------------

#. Download ``nanobench.h`` from the :download:`release <https://github.com/martinus/nanobench/releases/latest>`
   and make it available in your project. 

#. Create a .cpp file, e.g. ``nanobench.cpp``, where the bulk of nanobench is compiled.

   .. literalinclude:: ../test/app/nanobench.cpp
      :language: c++
      :linenos:
      :caption: nanobench.cpp

#. Compile e.g. with ``g++ -O3 -I../include -c nanobench.cpp``. This compiles
   the bulk of nanobench, and took 2.4 seconds on my machine. It needs to be compiled only once whenever you upgrade nanobench.


CMake Integration
-----------------

``nanobench`` can be integrated with CMake's `FetchContent <https://cmake.org/cmake/help/latest/module/FetchContent.html>`_ or as
a `git submodule <https://git-scm.com/book/en/v2/Git-Tools-Submodules>`_. Here is a full example how to this can be done:

.. literalinclude:: code/CMakeLists.txt
   :language: CMake
   :linenos:
   :caption: CMakeLists.txt

Usage
=====


#. Create the actual benchmark code, in ``full_example.cpp``:

   .. literalinclude:: code/full_example.cpp
      :language: c++
      :linenos:
      :caption: full_example.cpp

   The most important entry entry point is :cpp:class:`ankerl::nanobench::Bench`. It creates a benchmarking object,
   optionally configures it, and then runs the code to benchmark with :cpp:func:`run() <ankerl::nanobench::Bench::run()>`.

#. Compile and link the example with 

   .. code:: sh
   
      g++ -O3 -I../include nanobench.o full_example.cpp -o full_example
      
   This takes just 0.28 seconds on my machine.

#. Run ``./full_example``, which gives an output like this:

   .. code:: text

      |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
      |--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:----------
      |                5.63 |      177,595,338.98 |    0.0% |            3.00 |           17.98 |  0.167 |           1.00 |    0.1% |      0.00 | `compare_exchange_strong`

   Which renders as

   ==================== ===================== ========= ================= ================= ======== ================ ========= =========== ==================
                  ns/op                  op/s      err%            ins/op            cyc/op      IPC           bra/op     miss%       total   benchmark
   ==================== ===================== ========= ================= ================= ======== ================ ========= =========== ==================
                   5.63        177,595,338.98      0.0%              3.00             17.98    0.167             1.00      0.1%        0.00   ``compare_exchange_strong``
   ==================== ===================== ========= ================= ================= ======== ================ ========= =========== ==================

   Which means that one ``x.compare_exchange_strong(y, 0);`` call takes
   5.63ns on my machine (wall-clock time), or ~178 million operations per second. Runtime
   fluctuates by around 0.0%, so the results are very stable. Each call
   required 3 instructions, which took ~18 CPU cycles. There was a single branch per call,
   with only 0.1% mispredicted. 

Nanobench does not come with a test runner, so you can easily use it with any framework you like.  In the remaining examples, I'm
using `doctest <https://github.com/onqtam/doctest>`_ as a unit test framework.

.. important::

   **The five columns you always get are** ``ns/op``, ``op/s``, ``err%``, ``total`` and ``benchmark``.
   Everything between ``err%`` and ``total`` above - ``ins/op``, ``cyc/op``, ``IPC``, ``bra/op`` and ``miss%`` -
   comes from CPU performance counters, which nanobench can only read **on Linux**, through
   `perf events <http://web.eece.maine.edu/~vweaver/projects/perf_events/>`_. Elsewhere - and inside most
   containers and virtual machines, even Linux ones - those columns are silently left out, and your table
   looks like this instead:

   .. code:: text

      |               ns/op |                op/s |    err% |     total | benchmark
      |--------------------:|--------------------:|--------:|----------:|:----------
      |                5.63 |      177,595,338.98 |    0.0% |      0.00 | `compare_exchange_strong`

   That is not a misconfiguration of your benchmark. On Linux you may be able to get the extra columns by
   `changing permissions <https://www.kernel.org/doc/html/latest/admin-guide/perf-security.html#unprivileged-users>`_
   through ``perf_event_paranoid`` or an ACL.


Output Columns
==============

Each row is one benchmark. All measurements are the **median over the epochs** (11 by default), never a
single reading, and ``op`` refers to whatever you set with :cpp:func:`unit() <ankerl::nanobench::Bench::unit()>`
and :cpp:func:`batch() <ankerl::nanobench::Bench::batch()>` - by default a single call of your lambda.

================ ========== =================================================================================
Column           Platform   Meaning
================ ========== =================================================================================
``ns/op``        all        Wall-clock time for one operation. The header follows
                            :cpp:func:`timeUnit() <ankerl::nanobench::Bench::timeUnit()>`, so it can also read
                            ``ms/op``, ``us/op`` or ``ps/op``.
``op/s``         all        Operations per second - simply the reciprocal of the time per operation.
``err%``         all        `Median absolute percentage error <https://en.wikipedia.org/wiki/Mean_absolute_percentage_error>`_
                            of the per-epoch timings: how much the individual epochs disagreed with each
                            other. It is a stability measure of *this* run, not a confidence interval, and
                            not a comparison against any other benchmark. From 5% on the row is flagged as
                            unstable with a ``:wavy_dash:`` marker. The marker also flags epochs too short
                            for the clock to time, whatever ``err%`` says.
``ins/op``       Linux only Retired CPU instructions per operation.
``cyc/op``       Linux only CPU cycles per operation.
``IPC``          Linux only Instructions per cycle, i.e. ``ins/op`` divided by ``cyc/op``. Higher is better;
                            it says how well the operation keeps the pipeline busy.
``bra/op``       Linux only Retired branch instructions per operation.
``miss%``        Linux only Percentage of those branches that were mispredicted.
``total``        all        **Total wall-clock time in seconds** that this row cost to measure - the sum over
                            all epochs of iterations times elapsed time. It is the price you paid for the
                            measurement, not a property of the code being benchmarked. Use it to find
                            benchmarks that make your suite slow.
``benchmark``    all        The benchmark name. :cpp:func:`title() <ankerl::nanobench::Bench::title()>`
                            sets this column's heading.
================ ========== =================================================================================

When :cpp:func:`relative() <ankerl::nanobench::Bench::relative()>` is enabled, a leading ``relative`` column
is added that compares each row against the first one.

.. note::

   Nanobench measures **time** and, where available, the CPU performance counters listed above. It does not
   measure memory usage, allocations, or peak RSS - use a heap profiler such as
   `heaptrack <https://github.com/KDE/heaptrack>`_ or ``valgrind --tool=massif`` for that, or count
   allocations yourself and report them with :cpp:func:`context() <ankerl::nanobench::Bench::context()>`.


Choosing the Columns
--------------------

The full table is over 150 characters wide and wraps in most terminals. Hide what you are not reading
with :cpp:func:`hideColumn() <ankerl::nanobench::Bench::hideColumn()>`, which takes an
:cpp:enum:`ankerl::nanobench::Column`:

.. code-block:: c++

   ankerl::nanobench::Bench()
       .hideColumn(ankerl::nanobench::Column::instructions)
       .hideColumn(ankerl::nanobench::Column::cycles)
       .hideColumn(ankerl::nanobench::Column::ipc)
       .run("narrow", [] { /* ... */ });

Hiding only changes what is printed - the measurement still happens, and
:cpp:func:`results() <ankerl::nanobench::Bench::results()>` and the render templates are unaffected.
:cpp:func:`showColumn() <ankerl::nanobench::Bench::showColumn()>` puts one back.

Columns that are redundant for your benchmark are worth dropping too. With
:cpp:func:`unit() <ankerl::nanobench::Bench::unit()>` set to something like ``MFlop``, ``MFlop/s`` is the
number you read and ``ns/MFlop`` is the same information inverted:

.. code-block:: c++

   bench.unit("MFlop").hideColumn(ankerl::nanobench::Column::timePerUnit);

.. tip::

   :cpp:func:`performanceCounters(false) <ankerl::nanobench::Bench::performanceCounters()>` hides all five
   counter columns at once *and* stops measuring them, which is usually what you want if you never look
   at them.


Showing Context as Columns
--------------------------

Context variables set with :cpp:func:`context() <ankerl::nanobench::Bench::context()>` are otherwise only
reachable from a render template, which makes parameterised benchmarks hard to read on the console.
:cpp:func:`contextColumn() <ankerl::nanobench::Bench::contextColumn()>` puts one in the table:

.. code-block:: c++

   ankerl::nanobench::Bench bench;
   bench.performanceCounters(false).contextColumn("threads");

   for (int threads : {1, 4, 16}) {
       bench.context("threads", std::to_string(threads))
            .run("parallel sum", [&] { /* ... */ });
   }

.. code-block:: text

   |  threads |               ns/op |                op/s |    err% |     total | benchmark
   |---------:|--------------------:|--------------------:|--------:|----------:|:----------
   |        1 |               95.32 |       10,490,357.51 |    0.4% |      0.00 | `parallel sum`
   |        4 |               27.11 |       36,886,742.02 |    0.7% |      0.00 | `parallel sum`
   |       16 |               11.80 |       84,745,762.71 |    1.2% |      0.00 | `parallel sum`

Context columns come before the measurements, in the order you name them. A row whose context does not
have the variable gets an empty cell rather than a missing column, so the table stays rectangular.


Examples
========


Something Fast
--------------

Let’s benchmarks how fast we can do ``x += x`` for ``uint64_t``:

.. literalinclude:: ../test/tutorial_fast_v1.cpp
   :language: c++
   :linenos:
   :caption: tutorial_fast_v1.cpp

After 0.2ms we get this output:

.. code-block:: text

   |               ns/op |                op/s |    err% |     total | benchmark
   |--------------------:|--------------------:|--------:|----------:|:----------
   |                   - |                   - |       - |         - | :boom: `++x` (iterations overflow. Maybe your code got optimized away?)

No data there! We only get ``:boom: iterations overflow.``.  The compiler could optimize ``x += x``
away because we never used the output. Thanks to ``doNotOptimizeAway``, this is easy to fix:

.. literalinclude:: ../test/tutorial_fast_v2.cpp
   :language: c++
   :linenos:
   :caption: tutorial_fast_v2.cpp
   :emphasize-lines: 8

This time the benchmark runs for 2.2ms and we actually get reasonable data:

.. code-block:: text

   |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
   |--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:----------
   |                0.31 |    3,192,444,232.50 |    0.0% |            1.00 |            1.00 |  0.998 |           0.00 |    0.0% |      0.00 | `++x`

It's a very stable result. One run the op/s is 3,192 million/sec, the next time I execute it I get 3,168 million/sec. It always takes 
1.00 instructions per operation on my machine, and can do this in ~1 cycle.


Something Slow
--------------

Let's benchmark if sleeping for 100ms really takes 100ms.

.. literalinclude:: ../test/tutorial_slow_v1.cpp
   :language: c++
   :linenos:
   :caption: tutorial_slow_v1.cpp

After 1.1 seconds I get

.. code-block:: text

   |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
   |--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:---------------------
   |      100,125,753.00 |                9.99 |    0.0% |           51.00 |        7,714.00 |  0.007 |          11.00 |   90.9% |      1.10 | `sleep 100ms, auto`


So we actually take 100.125ms instead of 100ms. Next time I run it, I get 100.141. Also a very stable result. Interestingly, sleep takes 51 instructions but 7,714 cycles - so we only got 0.007 instructions per cycle. That's extremely low, but expected of ``sleep``. It also required 11 branches, of which 90.9% were mispredicted on average.

If the extremely slow 1.1 second is too much for you, you can manually configure the number of evaluations (epochs):

.. literalinclude:: ../test/tutorial_slow_v2.cpp
   :language: c++
   :linenos:
   :caption: tutorial_slow_v2.cpp

.. code-block:: text

   |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
   |--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:----------
   |      100,099,096.00 |                9.99 |    0.0% |           51.00 |        7,182.00 |  0.007 |          11.00 |   90.9% |      0.30 | `sleep 100ms`

This time it took only 0.3 seconds, but with only 3 evaluations instead of 11. The err% will be less meaningful, but since the benchmark is so stable it doesn't really matter.


Something Unstable
------------------

Let's create an extreme artificial test that's hard to benchmark, because runtime fluctuates randomly: Each iteration
randomly skip between 0-254 random numbers:

.. literalinclude:: ../test/tutorial_fluctuating_v1.cpp
   :language: c++
   :linenos:
   :caption: tutorial_fluctuating_v1.cpp

After 2.3ms, I get this result:

.. code-block:: text

   |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
   |--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:----------
   |              334.12 |        2,992,911.53 |    6.3% |        3,486.44 |        1,068.67 |  3.262 |         287.86 |    0.7% |      0.00 | :wavy_dash: `random fluctuations` (Unstable with ~56.7 iters. Increase `minEpochIterations` to e.g. 567)

So on average each loop takes about 334.12ns, but we get a warning that the results are unstable. The median percentage error is 6.3% which is quite high, 

Let's use the suggestion and set the minimum number of iterations to 5000, and try again:

.. literalinclude:: ../test/tutorial_fluctuating_v2.cpp
   :language: c++
   :linenos:
   :caption: tutorial_fluctuating_v2.cpp
   :emphasize-lines: 10


The fluctuations are much better:

.. code-block:: text

   |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
   |--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:----------
   |              277.31 |        3,606,106.48 |    0.7% |        3,531.75 |          885.18 |  3.990 |         291.59 |    0.7% |      0.00 | `random fluctuations`


The results are  more stable, with only 0.7% error.

.. _Tutorial Comparing Results:


Untimed Setup
=============

Some benchmarks consume the thing they operate on: sorting a vector leaves it sorted, so the second
iteration measures sorting an already-sorted vector. :cpp:func:`setup() <ankerl::nanobench::Bench::setup()>`
runs a lambda that is *not* measured, so the state can be restored without polluting the result:

.. code-block:: c++

   std::vector<uint64_t> data = makeRandomData();
   std::vector<uint64_t> const pristine = data;

   ankerl::nanobench::Bench().setup([&] { data = pristine; })
                             .run("sort", [&] {
                                 std::sort(data.begin(), data.end());
                                 ankerl::nanobench::doNotOptimizeAway(data.data());
                             });

.. important::

   **The setup runs once per epoch, and a measured epoch defaults to a single call.** So the example
   above restores the unsorted data before every measured sort.

   Raise :cpp:func:`epochIterations() <ankerl::nanobench::Bench::epochIterations()>` to share one
   setup between many calls when the operation can be repeated as-is and only the starting state
   has to be established once - allocating a buffer, opening a file, warming a cache, restoring a
   value that the operation reads but does not destroy.

When every single call really does destroy the state, you have two honest options:

#. **One iteration per epoch.** :cpp:func:`epochIterations(1) <ankerl::nanobench::Bench::epochIterations()>`
   makes an epoch a single call - the default with ``setup()`` - so the setup effectively runs per iteration:

   .. code-block:: c++

      bench.epochs(1000)
           .setup([&] { data = pristine; })
           .run("sort", [&] { std::sort(data.begin(), data.end()); });

   The cost is accuracy: each epoch times the call together with one read of the clock, and that
   read costs about as much as the clock's resolution - some 20ns on Linux. That is a bias, not
   noise, so it only stops mattering when one call takes appreciably longer - roughly microseconds
   and up. ``err%`` cannot show it: on a clock that ticks in coarse steps every epoch reads the
   same, and ``err%`` comes out as 0.0%. So nanobench marks a row whose epochs are too short for the
   clock. Its suggested ``epochIterations`` shares one setup between calls, so it is no help here:
   when calls cannot share the setup, take option 2. Use many epochs.

#. **Measure the setup separately and subtract it.** Benchmark just the restoration, then benchmark
   restoration plus operation, and take the difference. More work, but it keeps the tight measurement
   loop tight, and for fast operations it is the more accurate answer.

.. note::

   Nanobench deliberately does not offer a ``PauseTiming()``/``ResumeTiming()`` pair inside the
   measurement loop. Starting and stopping the clock - and the Linux performance counters - around
   every iteration costs more than most operations worth benchmarking, which quietly destroys exactly
   the measurements it is meant to enable.


Comparing Results
=================
To compare results, keep the `ankerl::nanobench::Bench` object around, enable `.relative(true)`, and `.run(...)` your benchmarks. All benchmarks will be automatically compared to the first one.


As an example, I have implemented a comparison of multiple random number generators.
Here several RNGs are compared to a baseline calculated from `std::default_random_engine`.
I factored out the general benchmarking code so it's easy to use for each of the random number generators:


.. literalinclude:: ../test/example_random_number_generators.cpp
   :language: c++
   :linenos:
   :caption: example_random_number_generators.cpp (excerpt)
   :lines: 309-



Runs for 60ms and prints this table:

.. code-block:: text

   | relative |         ns/uint64_t |          uint64_t/s |    err% |    ins/uint64_t |    cyc/uint64_t |    IPC |   bra/uint64_t |   miss% |     total | Random Number Generators
   |---------:|--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:-------------------------
   |   100.0% |               35.87 |       27,881,924.28 |    2.3% |          127.80 |          114.61 |  1.115 |           9.77 |    3.7% |      0.00 | `std::default_random_engine`
   |   490.3% |                7.32 |      136,699,693.21 |    0.6% |           89.55 |           23.49 |  3.812 |           9.51 |    0.1% |      0.00 | `std::mt19937`
   | 1,767.4% |                2.03 |      492,786,582.33 |    0.6% |           24.38 |            6.48 |  3.761 |           1.26 |    0.6% |      0.00 | `std::mt19937_64`
   |    85.2% |               42.08 |       23,764,853.03 |    0.7% |          157.07 |          134.62 |  1.167 |          19.51 |    7.6% |      0.00 | `std::ranlux24_base`
   |   121.3% |               29.56 |       33,824,759.51 |    0.5% |           91.03 |           94.35 |  0.965 |          10.00 |    8.1% |      0.00 | `std::ranlux48_base`
   |    17.4% |              205.67 |        4,862,080.59 |    1.2% |          709.83 |          657.10 |  1.080 |         101.79 |   16.1% |      0.00 | `std::ranlux24_base`
   |     8.7% |              412.46 |        2,424,497.97 |    1.8% |        1,514.70 |        1,318.43 |  1.149 |         219.09 |   16.7% |      0.00 | `std::ranlux48`
   |    59.2% |               60.60 |       16,502,276.18 |    1.9% |          253.77 |          193.39 |  1.312 |          24.93 |    1.5% |      0.00 | `std::knuth_b`
   | 5,187.1% |                0.69 |    1,446,254,071.66 |    0.1% |            6.00 |            2.21 |  2.714 |           0.00 |    0.0% |      0.00 | `WyRng`
   | 1,431.7% |                2.51 |      399,177,833.54 |    0.0% |           21.00 |            8.01 |  2.621 |           0.00 |    0.0% |      0.00 | `NasamRng`
   | 2,629.9% |                1.36 |      733,279,957.30 |    0.1% |           13.00 |            4.36 |  2.982 |           0.00 |    0.0% |      0.00 | `Sfc4`
   | 3,815.7% |                0.94 |    1,063,889,655.17 |    0.0% |           11.00 |            3.01 |  3.661 |           0.00 |    0.0% |      0.00 | `RomuTrio`
   | 3,529.5% |                1.02 |      984,102,081.37 |    0.3% |            9.00 |            3.25 |  2.768 |           0.00 |    0.0% |      0.00 | `RomuDuo`
   | 4,580.4% |                0.78 |    1,277,113,402.06 |    0.0% |            7.00 |            2.50 |  2.797 |           0.00 |    0.0% |      0.00 | `RomuDuoJr`
   | 2,291.2% |                1.57 |      638,820,992.09 |    0.0% |           11.00 |            5.00 |  2.200 |           0.00 |    0.0% |      0.00 | `ankerl::nanobench::Rng`

It shows that :cpp:class:`ankerl::nanobench::Rng` is one of the fastest RNG, and has the least amount of
fluctuation. It takes only 1.57ns to generate a random ``uint64_t``, so ~638 million calls per
seconds are possible. To the left we show relative performance compared to ``std::default_random_engine``. 

.. note::

   Here pure runtime performance is not necessarily the best benchmark.
   Especially the fastest RNG's can be inlined and use instruction level parallelism
   to their advantage: they immediately return an old state, and while user code can
   already use that value, the next value is calculated in parallel. See the excellent paper
   at `romu-random <http://www.romu-random.org>`_ for details.


.. _ab-comparison:

Comparing Alternatives
======================

:cpp:func:`relative() <ankerl::nanobench::Bench::relative()>` runs one benchmark to completion, then
the next, and divides the two medians. That measures the machine as much as the code. Nanobench's own
test suite records the failure: two **identical** workloads came out 38% apart on a CI runner, while
each reported an ``err%`` of 0.5. ``err%`` is the spread *within* one benchmark; the comparison
depends on the spread *between* them, and nothing in that table tells you anything about it.

:cpp:func:`compare() <ankerl::nanobench::Bench::compare()>` compares two alternatives against each other inside
the same slice of time. A frequency ramp, a noisy neighbour or thermal throttling then hits both and
cancels out of the ratio, and what comes back is a ratio with a confidence interval:

.. literalinclude:: ../test/tutorial_compare.cpp
   :language: c++
   :linenos:
   :caption: tutorial_compare.cpp

Takes about 200ms and prints an ordinary nanobench table, with the ratio to the baseline and a
confidence interval for it as the first two columns:

.. code-block:: text

   | relative |              95% CI |               ns/op |                op/s |    err% |          ins/op |          cyc/op |    IPC |         bra/op |   miss% |     total | benchmark
   |---------:|--------------------:|--------------------:|--------------------:|--------:|----------------:|----------------:|-------:|---------------:|--------:|----------:|:----------
   |   100.0% |                     |                2.44 |      410,603,027.53 |    0.1% |           12.00 |           10.91 |  1.100 |           0.00 |   66.7% |      0.05 | `murmurhash3`
   |   240.8% |    239.1% .. 241.0% |                1.02 |      984,999,958.21 |    0.5% |            5.00 |            4.55 |  1.099 |           0.00 |  100.0% |      0.02 | `cheap`

     Summary
       `cheap` ran 2.41x faster than `murmurhash3`
       95% CI [2.39 .. 2.41], 52 paired rounds, interleaved

The measurement columns are the ones an ordinary table has, performance counters included - a
comparison collects them around every epoch anyway. Here they answer the *why*: ``cheap`` retires 5
instructions where ``murmurhash3`` retires 12, which is most of the 2.4x.

More than two alternatives works the same way - the first is still the baseline, and every other row
is measured against it in the same rounds. The counter columns are cut from this one to keep it
narrow:

.. code-block:: text

   | relative |              95% CI |         ns/uint64_t |          uint64_t/s |    err% |     total | random number generators
   |---------:|--------------------:|--------------------:|--------------------:|--------:|----------:|:-------------------------
   |   100.0% |                     |                1.71 |      585,550,044.56 |    0.5% |      0.04 | `std::mt19937`
   |    89.9% |      89.5% .. 90.2% |                1.90 |      526,080,588.04 |    0.5% |      0.04 | `std::mt19937_64`
   |    45.1% |      44.8% .. 45.3% |                3.79 |      263,924,311.10 |    0.4% |      0.08 | `std::minstd_rand`
   |   348.5% |    345.8% .. 349.7% |                0.49 |    2,044,545,305.41 |    0.5% |      0.01 | `nanobench::Rng`
   |    86.6% |      85.5% .. 88.3% |                1.97 |      507,383,045.80 |    2.2% |      0.04 | `lcg by hand`

     Summary
       `nanobench::Rng` is fastest of 5, 3.48x ahead of `std::mt19937`
       95% CI [3.46 .. 3.50], intervals corrected for 4 comparisons, 55 paired rounds, interleaved

The interval column is the thing to read. ``std::mt19937_64`` at 89.9% has an interval of
``89.5% .. 90.2%``, which excludes 100% - it really is slower. An interval that *contains* 100%
means this experiment did not tell that row apart from the baseline, whatever its percentage says.

.. note::

   Picking the winner out of many is a selection rather than a test: whichever came out on top is
   flattered by the same luck that put it there. So the summary does not claim a winner on its own -
   it says how far ahead of the *runner-up* it is, with an interval on that, and says plainly when
   the top two were not separated.

Reading the output
------------------

**Read the table alongside the summary.** Check the median time and ``err%`` for each alternative
just as you would for :cpp:func:`run() <ankerl::nanobench::Bench::run()>`. The ratio alone cannot
tell you how long either operation took or how much its measurements varied.

**The interval, not the ratio, is the result.** ``2.41x`` alone is a number; ``2.41x, 95% CI [2.39 ..
2.41]`` is a claim you can defend in a code review. If the interval were ``[0.9 .. 1.8]`` the point
estimate would still say 1.3x, and it would still mean nothing.

**"No difference resolved" is not "the same speed."** It says this experiment did not separate them,
which is usually a reason to raise :cpp:func:`epochs() <ankerl::nanobench::Bench::epochs()>` rather
than a conclusion. :cpp:func:`isSignificant() <ankerl::nanobench::CompareResult::isSignificant()>` is
exactly the question of whether the interval excludes 1.

**Watch for tied rounds.** The message ``up to 38 of 52 rounds tied at the clock's resolution``
reports the largest tie count against the baseline. Longer epochs can help the clock distinguish
the operations. Try increasing :cpp:func:`minEpochTime() <ankerl::nanobench::Bench::minEpochTime()>`
when using automatic sizing.

**Use more rounds than the default.** With two alternatives and millisecond epochs, ``epochs(52)``
costs about a tenth of a second. A finite 95% interval needs at least six usable pairs, so
``compare()`` runs at least six rounds. More alternatives can raise that minimum.

How it works
------------

Everything below is a choice, and each one is there because leaving it out changes the answer. They
fall into three groups: what gets run, how a round is reduced to one number, and how those numbers
become an interval.

Designing the experiment
~~~~~~~~~~~~~~~~~~~~~~~~

#. **A fixed iteration count, calibrated once up front.** :cpp:func:`run() <ankerl::nanobench::Bench::run()>`
   adapts the count as it goes; ``compare()`` does not. An iteration count that drifted between rounds
   would be a second thing changing while the comparison is being made.

   Calibration grows the count until an epoch's worth of time has passed, then measures that count a
   second time before believing it. One reading is one interruption away from being far too high, and
   the count grows in steps of up to ten, so a single preempted attempt would end the search an order
   of magnitude early and every epoch of the comparison would come out that much shorter than it was
   asked to be. On a shared machine that is not a remote possibility - it is what a CI runner does
   several times an hour.

#. **The same count for both sides.** Each timed epoch includes about one clock read. Performance
   counters start and stop outside the timed interval. The fixed timing overhead is divided by the
   iteration count. Calibrating each side separately gives them slightly different counts and
   amortizes the overhead differently between them. That is a systematic bias in the ratio, which no
   amount of pairing removes: it measured 1.2% on 200µs epochs.

   Which count they share is a second question. The smallest of them is the slowest alternative's -
   it needs the fewest iterations to fill an epoch - so taking it is what keeps that alternative
   inside :cpp:func:`maxEpochTime() <ankerl::nanobench::Bench::maxEpochTime()>`. But it also makes
   every faster alternative run an epoch shorter than the target by however much faster it is: a 1ns
   operation next to a 50ns one would get a fiftieth of an epoch. So the shared count is raised until
   the *fastest* alternative clears ``clockResolution() * clockResolutionMultiple()``, the length
   this library calls long enough to measure - normally far below
   :cpp:func:`minEpochTime() <ankerl::nanobench::Bench::minEpochTime()>`, so it only binds where the
   spread is wide or the clock is coarse. Once the alternatives are far enough apart the two cannot
   both hold, and the maximum wins: a comparison measured coarsely is better than one whose epochs
   are a thousand times longer than they were asked to be.

#. **Interleaving.** One epoch of each alternative per round, adjacent in time, rather than all of A
   and then all of B. Anything that affects all of them - a frequency ramp, a noisy neighbour,
   thermal throttling - is then common to the round and cancels out of the differences.

#. **Position balanced within each block of rounds.** Interleaving alone is not enough, because
   *within* a round the alternatives still run one after another: whatever goes first pays the cold
   cache, and whatever goes last runs on a slightly hotter core. If one alternative were always
   first, that cost would be attributed to it rather than to its position.

   The fix is to rotate. With ``N`` alternatives the rounds are arranged so that **every alternative
   runs in every position equally often**. With two alternatives that construction is literally
   ``ABBA``::

       round 0:  A B
       round 1:  B A

   A is first once and second once; so is B. With three it is a *cyclic Latin square* - the same
   idea, one row per rotation::

       round 0:  A B C
       round 1:  B C A
       round 2:  C A B

   Read down any column: each alternative appears in it exactly once. Read across any row: each
   alternative appears once per round. That is what makes ``ABBA`` and the ``N``-way case the
   same rule rather than two different ones - ``ABBA`` is just this square at ``N`` = 2.

   Equal mean positions are not enough, though, because the ratio is a **median**. In the square
   above, B's position minus A's is +1, +1 and -2. The mean is zero, but the median is +1, so a
   cost that depends on the position would end up in the reported ratio. With two alternatives the
   differences are +1 and -1 and the problem does not exist. From three on, the square is
   therefore followed by its **mirror image**, every row reversed::

       round 3:  C B A
       round 4:  A C B
       round 5:  B A C

   which turns every difference into its negation: -1, -1 and +2. Over the six rounds the
   differences are symmetric around zero, and so is their median. A **block** is ``N`` rounds for
   two alternatives and ``2N`` from three on. Simulated with identical alternatives, a cost per
   position and no noise, the square alone reported a three-way median off by at least half that
   cost in 61% of the comparisons over 12 rounds, and the square with its mirror in none.

#. **The permutation re-randomized per block.** The rotation fixes the *relative* order for a whole
   block, so a fixed starting permutation would repeat the same cycle forever and could line up with
   a periodic disturbance. Each block therefore starts from a fresh random permutation, which is then
   rotated. At ``N`` = 2 this is what picks ``ABBA`` or ``BAAB``.

#. **Rounds rounded up to whole blocks, and never fewer than six.** A partial block leaves some
   alternative having run in the first position more often than the others, which is the imbalance
   the square exists to remove, so :cpp:func:`epochs() <ankerl::nanobench::Bench::epochs()>` is
   rounded up to the next whole block. Six is the floor because fewer than six rounds cannot
   support a 95% statement at all - see the sign test below - and reporting one anyway would be
   inventing confidence rather than measuring it. With the intervals corrected for several
   comparisons the floor rises further, so a wide table is given the rounds its own interval needs.

.. note::

   The ordering balances **position**, not in general **carryover**. In a cyclic square each
   alternative is always immediately preceded by the same neighbour - in the ``A B C`` square above,
   ``C`` never follows anything but ``B``. The mirror adds the other direction, so with exactly three
   alternatives each one is preceded by each of the others equally often, which is a Williams
   design. From four on it is not: ``C`` then follows only ``B`` and ``D``. If one alternative leaves
   the cache or the branch predictor in a state that particularly helps or hurts the next one, that
   effect is not balanced away, only re-randomized between blocks. The per-block reshuffle is what
   keeps it from becoming systematic.

Reducing a round to one number
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

#. **The log ratio,** ``ln(tA) - ln(tB)``. A speedup is multiplicative, and logs turn that into a
   difference, which is what every statistic below assumes. It also makes the scale symmetric: twice
   as fast and half as fast are the same distance from zero, where the raw ratios 2.0 and 0.5 are
   not. The logarithm preserves the ordering of the ratios. With an odd number of usable pairs,
   exponentiating the median gives the middle ratio. With an even number, it gives the geometric
   mean of the two middle ratios.

#. **Rounds where either side measured zero are dropped.** The logarithm of zero is not a large
   number, it is negative infinity, and a single one of those makes every statistic downstream
   meaningless. A round with no measurable time carries no ratio, so it carries no information.

Estimating and reporting
~~~~~~~~~~~~~~~~~~~~~~~~

#. **The median as the point estimate.** Its breakdown point is 50%: half the rounds can be
   arbitrarily corrupted before it moves at all. A mean has a breakdown point of zero - one
   descheduled round is enough to shift it - and benchmark timings are exactly the kind of data that
   produces the occasional wild value. This is the same reasoning behind nanobench reporting a median
   and an ``err%`` rather than a mean and a standard deviation.

#. **The sign test for the interval.** The interval is a pair of order statistics: with *n* rounds,
   the k-th smallest and k-th largest log ratios, where *k* is the largest one whose binomial tail
   still fits in 2.5% divided by the number of comparisons. The calculation uses the binomial
   distribution at every sample size. It assumes independent rounds and requires no symmetry
   or finite variance. Without resampling, the same measurements always give the same interval.

#. **Significance is the interval excluding 1.** :cpp:func:`isSignificant() <ankerl::nanobench::CompareResult::isSignificant()>`
   asks only that, which is the same thing as a two-sided test at 5% - and it is reported as an
   interval rather than a p-value because the interval says how big the difference is as well as
   whether there is one.

#. **Tied rounds are counted and reported.** When both sides land on the same tick, that round says
   the clock could not tell them apart, which is different information from the two being equally
   fast. If both order statistics fall among the ties, the interval collapses to ``1.00x .. 1.00x``.
   The count helps identify measurements limited by the clock's resolution.

What was rejected
~~~~~~~~~~~~~~~~~

The interval was the hard choice. Measured on right-skewed differences whose true median is exactly
zero - which is what paired timings look like when one side has the heavier tail, since an operation
can be arbitrarily slower but never faster than its floor:

.. list-table::
   :header-rows: 1
   :widths: 20 12 68

   * - Method
     - Coverage
     - Why
   * - **sign test**
     - **96.7%**
     - Used. Assumes independence and nothing else. Slightly conservative, and about 10% wider than
       the bootstrap - which is the right direction to err for a number that ends up in a pull
       request.
   * - percentile bootstrap
     - 95.0%
     - Converges slowly for a median. Resampling also makes the reported interval depend on the
       random seed.
   * - Wilcoxon / Hodges-Lehmann
     - 91.5%
     - Narrowest, and wrong here: it wants the differences symmetric about their median, which is
       precisely what skewed timings do not give. It also estimates the *pseudomedian*, so its
       interval would not be an interval for the number being reported.
   * - t-interval
     - n/a
     - Wants normality and a finite variance, and has a breakdown point of zero.

Serial correlation, and why warmup is not the answer
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The one assumption every method above shares is that the rounds are independent. Benchmark rounds
have every reason not to be: frequency and thermal state persist across them, so a slow round makes
the next one more likely to be slow too. Positive autocorrelation would make any of these intervals
narrower than they should be.

Measured over 200 rounds of two identical operations, lag-1 autocorrelation:

================================== ==================
Series                             lag-1 correlation
================================== ==================
raw per-round times                +0.10
paired log ratios                  -0.08 .. -0.01
paired, first 20 rounds discarded  -0.07 .. -0.01
================================== ==================

The correlation is real, and it is in the **raw** times. It is not in the paired differences,
because that is what pairing is for: the drift is common to both sides of a round and subtracts out.
What is left is slightly *negative*, which makes the interval conservative rather than too narrow -
consistent with the false-positive rate measured below the nominal 5% rather than above it.

.. note::

   This is also why :cpp:func:`warmup() <ankerl::nanobench::Bench::warmup()>` is not the fix it looks
   like. Discarding the first twenty rounds - a warmup by another name - moves none of the numbers
   above, because calibration has already run each side for about a full epoch before the first round
   starts. ``compare()`` does honor ``warmup()`` if you set it, but do not expect it to buy an honest
   interval that pairing has not already bought.

   The measurements above are one machine and one workload. A laptop that thermally throttles under
   sustained load could look different, and a block bootstrap would be the principled answer if it
   ever does.

.. warning::

   **Interleaving is a different measurement from running either side alone.** Each alternative runs
   with the other's cache and branch predictor state. That is usually the more honest number for
   "which should I ship", and it is the wrong number for "how fast is this in isolation" - use
   :cpp:func:`run() <ankerl::nanobench::Bench::run()>` for that.

.. note::

   This resolves differences down to about 0.1%, which means it also resolves differences caused by
   where the compiler happened to put the code. Two *distinct* functions doing identical arithmetic
   report a difference about 10% of the time. That is a real difference - just not the one you meant
   to measure - so treat a sub-percent result as a question about code layout rather than about the
   algorithm.

.. note::

   The interval assumes the rounds are independent, and strictly they are not: thermal and frequency
   state persist across them. Interleaving removes drift from each paired difference but does not make
   the differences independent, and positive autocorrelation makes any such interval narrower than it
   should be. In practice the measured error rate lands slightly *below* the nominal 5% rather than
   above it, but the assumption is worth knowing about before trusting a very tight interval.


.. _asymptotic-complexity:

Asymptotic Complexity
=====================

It is possible to calculate asymptotic complexity (Big O) from multiple runs of a benchmark. Run the
benchmark with different complexity N, then nanobench can calculate the best fitting curve. 

The following example finds out the asymptotic complexity of ``std::set``'s ``find()``.

.. literalinclude:: ../test/tutorial_complexity_set.cpp
   :language: c++
   :linenos:
   :caption: tutorial_complexity_set.cpp

The loop runs the benchmark 10 times, with different set sizes from 10 to 10k.

.. note::
 
   Each of the 10 benchmark runs automatically scales the number of iterations so results are still
   fast and accurate. In total the whole test takes about 90ms.

The :cpp:class:`Bench <ankerl::nanobench::Bench>` object holds the benchmark results of the 10 benchmark runs. Each benchmark is recorded with a
different setting for :cpp:func:`complexityN <ankerl::nanobench::Bench::complexityN>`.

After the benchmark prints the benchmark results, we calculate & print the Big O of the most important complexity functions.
``std::cout << bench.complexityBigO() << std::endl;`` prints e.g. this markdown table:

.. code-block:: text

   |   coefficient |   err% | complexity
   |--------------:|-------:|------------
   |   6.66562e-09 |  29.1% | O(log n)
   |   1.47588e-11 |  58.3% | O(n)
   |   1.10742e-12 |  62.6% | O(n log n)
   |   5.15683e-08 |  63.8% | O(1)
   |   1.40387e-15 |  78.7% | O(n^2)
   |   1.32792e-19 |  85.7% | O(n^3)

The table is sorted, best fitting complexity function first. So
:math:`\mathcal{O}(\log{}n)` provides the best approximation for the complexity. Interestingly, in that case error compared to
:math:`\mathcal{O}(n)` is not very large, which can be an indication that even though the red-black tree should theoretically have
logarithmic complexity, in practices that is not perfectly the case.


.. _templating:

Rendering Mustache-like Templates
=================================

Nanobench comes with a powerful `Mustache <https://mustache.github.io/>`_-like template mechanism to process the benchmark
results into all kinds of formats. You can find a full description of all possible tags at :cpp:func:`ankerl::nanobench::render()`.

Several preconfigured format exist in the namespace ``ankerl::nanobench::templates``. Rendering these templates can be done
with either :cpp:func:`ankerl::nanobench::render()`, or directly with :cpp:func:`ankerl::nanobench::Bench::render()`.

The following example shows how to use the `CSV - Comma-Separated Values`_ template, without writing the standard output.

.. literalinclude:: ../test/tutorial_render_simple.cpp
   :language: c++
   :linenos:
   :emphasize-lines: 12,17
   :caption: tutorial_render_simple.cpp


In line 11 we call :cpp:func:`Bench::output() <ankerl::nanobench::Bench::output()>` with ``nullptr``, thus disabling the standard output.

After the benchmark we directly call :cpp:func:`Bench::render() <ankerl::nanobench::Bench::render()>` in line 16. Here we use the 
CSV template, and write the rendered output to ``std::cout``. When running, we get just the CSV output to the console which looks like this:

.. literalinclude:: _generated/tutorial_render_simple.txt
   :language: text

Nanobench comes with a few preconfigured templates, residing in the namespace ``ankerl::nanobench::templates``. To demonstrate what these templates can do,
here is a simple example that benchmarks two random generators ``std::mt19937_64`` and ``std::knuth_b`` and prints both the template and the rendered
output:

.. literalinclude:: ../test/tutorial_mustache.cpp
   :language: c++
   :linenos:

Nanobench allows to specify further context information, which may be accessed using ``{{context(name)}}`` where ``name`` names a variable defined via :cpp:func:`Bench::context() <ankerl::nanobench::Bench::context()>`.

.. literalinclude:: ../test/tutorial_context.cpp
   :language: c++
   :linenos:


Time Units in Templates
-----------------------

``elapsed`` is in **seconds**, which is rarely what a report should contain, and the template language has
no arithmetic to rescale it. So the time measure also comes in ``elapsedms``, ``elapsedus`` and
``elapsedns``:

.. code-block:: text

   "name";"min_ms";"median_ns"
   {{#result}}"{{name}}";{{minimum(elapsedms)}};{{median(elapsedns)}}
   {{/result}}

All of them are per iteration, exactly like ``elapsed``. ``{{medianAbsolutePercentError(...)}}`` is a
relative error, so it is the same number whichever you ask for.

.. note::

   Two things that are easy to mix up here:

   * ``{{unit}}`` renders :cpp:func:`Bench::unit() <ankerl::nanobench::Bench::unit()>`, which is what a
     *batch* counts - ``op`` by default, or ``byte``, ``MFlop`` and so on. It is not a time unit, which is
     why it prints ``op`` next to a value in seconds.
   * :cpp:func:`Bench::timeUnit() <ankerl::nanobench::Bench::timeUnit()>` only changes the ``ns/op``
     column of the console table. It does not affect what templates render; use the suffixed measures
     above for that.

.. _tutorial-template-csv:

CSV - Comma-Separated Values
----------------------------

The function :cpp:func:`ankerl::nanobench::templates::csv` provides this template:

.. literalinclude:: _generated/mustache.template.csv
   :language: text
   :linenos:

This generates a compact CSV file, where entries are separated by a semicolon `;`. Run with the example, I get this output:

.. literalinclude:: _generated/mustache.render.csv
   :language: text
   :linenos:

Rendered as CSV table:

.. csv-table::
   :file: _generated/mustache.render.csv
   :header-rows: 1
   :delim: ;

Note that the CSV template doesn't provide all the data that is available.


.. _tutorial-template-compare-csv:

CSV for a comparison
--------------------

:cpp:func:`Bench::compare() <ankerl::nanobench::Bench::compare()>` returns a
:cpp:class:`CompareResult <ankerl::nanobench::CompareResult>`, which carries something the templates
above cannot express: a ratio and the confidence interval around it. Those come from the paired
measurement and are the reason to run a comparison rather than two independent benchmarks, so they
need a way out of the process that is not the printed table.
:cpp:func:`ankerl::nanobench::templates::compareCsv` is that way:

.. code-block:: cpp

   auto bench = ankerl::nanobench::Bench().output(nullptr);
   auto const cmp = bench.compare("v1", [&] { v1(); }, "v2", [&] { v2(); });
   ankerl::nanobench::render(ankerl::nanobench::templates::compareCsv(), cmp, std::cout);

.. code-block:: text

   "title";"name";"relative";"relative low";"relative high";"significant";"tied rounds";"rounds";"elapsed";"error %"
   "benchmark";"v1";1;1;1;0;0;12;1.0293e-08;0.0091
   "benchmark";"v2";1.4271;1.3702;1.4884;1;0;12;7.2126e-09;0.0083

``relative`` is the baseline's time over this alternative's, so above 1 means faster than the
baseline; ``relative low`` and ``relative high`` bracket it, and ``significant`` is 1 when that
interval excludes the baseline. Inside ``{{#alternative}}`` every tag a result template understands
works too, so ``{{median(elapsed)}}`` and ``{{title}}`` are available alongside them, and
``{{rounds}}`` and ``{{comparisons}}`` can be used anywhere.

A pair with a zero time on either side has no log ratio. If too few usable pairs remain for a
finite interval, the bounds are zero and infinity, and ``significant`` is 0. The upper bound can
render as ``inf``. In JSON templates use ``{{relativeHighOrNull}}`` to write ``null`` in that case.

Sweeping a parameter is what this is for: run one comparison per size, render a row for each, and the
result is a table of ratios with their uncertainty that a plot can be drawn from. Do give it enough
rounds -- see :ref:`tutorial-compare-precision`.


.. _tutorial-compare-precision:

How precise is a comparison?
----------------------------

The interval that :cpp:func:`Bench::compare() <ankerl::nanobench::Bench::compare()>` reports is
computed from the rounds it ran, and the default 11 is not many: on an ordinary machine that leaves
the interval on a ratio about 25% wide, which cannot tell a 10% difference from no difference at all.
The number of rounds a given precision needs depends on how noisy the machine is, so it cannot be
written into a program that has to run on more than one.

:cpp:func:`Bench::targetIntervalWidth() <ankerl::nanobench::Bench::targetIntervalWidth()>` asks for
the precision instead of the count:

.. code-block:: cpp

   auto bench = ankerl::nanobench::Bench().targetIntervalWidth(0.05).maxEpochs(500);

The width is in log space, which for the small widths worth asking for is the width of the interval
as a fraction of the ratio: ``0.05`` pins the ratio to about ±2.5%.

compare() then runs two stages. The first is ``epochs()`` rounds and exists only to see how noisy the
measurement is; the second runs as many rounds as that implies, and the reported result comes from
the second stage alone. That split is deliberate. A rule that watched one growing sample and stopped
as soon as it looked tight enough would stop preferentially on the samples that happen to look tight,
and the interval would then cover less often than its confidence claims -- the optional-stopping
mistake. Deciding from data that is then discarded leaves the second stage's interval exactly as good
as it says it is. The price is the pilot, a fixed ``epochs()`` rounds.

Simulated over 4000 trials against skewed noise, asking for a width of 0.2 at a nominal 95%: two
stages cover 96.0% of the time, and the same rule watching one growing sample covers 92.9% while
using half the rounds. The first is the sign test's usual slight over-coverage from discreteness; the
second is an interval that quietly means less than it says.

A machine too noisy to reach the target within
:cpp:func:`maxEpochs() <ankerl::nanobench::Bench::maxEpochs()>` stops at the last complete block
within that limit. The second stage always runs at least as many rounds as the pilot.


.. _tutorial-template-html:

HTML Box Plots
--------------

With the template :cpp:func:`ankerl::nanobench::templates::htmlBoxplot()` you get a `plotly <https://plotly.com/javascript/>`_ based HTML output which generates
a boxplot of the runtime. The template is rather simple.

.. literalinclude:: _generated/mustache.template.html
   :language: xml
   :linenos:

This generates a nice interactive boxplot, which gives a nice visual showcase of the runtime performance of the evaluated benchmarks. Each epoch is visualized as a dot,
and the boxplot itself shows median, percentiles, and outliers. You'll might want to increase the default number of epochs for an even better visualization result.

.. raw:: html
   :file: _generated/mustache.render.html


.. _tutorial-template-json:

JSON - JavaScript Object Notation
---------------------------------

The :cpp:func:`ankerl::nanobench::templates::json` template gives everything, all data that is available, from all runs. The template is therefore quite complex:

.. literalinclude:: _generated/mustache.template.json
   :language: text
   :linenos:

This also gives the data from each separate :cpp:func:`ankerl::nanobench::Bench::epochs()`, not just the accumulated data as in the CSV template.

.. literalinclude:: _generated/mustache.render.json
   :language: json
   :linenos:

.. _tutorial-template-pyperf:

pyperf - Python pyperf module Output
------------------------------------

`Pyperf <https://pyperf.readthedocs.io/en/latest/>`_ is a powerful tool for benchmarking and system tuning, and it can also analyze 
benchmark results. This template allows generation of output so it can be used for further analysis with pyperf.

.. note::

   Pyperf supports only a single benchmark result per generated output, so it is best to create a new
   ``Bench`` object for each benchmark.

The template looks like this. Note that it directly makes use of ``{{#measurement}}``, which is only possible when there is a single result in the benchmark.

.. literalinclude:: _generated/mustache.template.pyperf
   :language: text
   :linenos:

Here is an example that generates pyperf compatible output for a benchmark that shuffles a vector:

.. literalinclude:: ../test/example_pyperf.cpp
   :language: cpp
   :linenos:
   :caption: example_pyperf.cpp

This benchmark run creates the two files ``pyperf_shuffle_std.json`` and ``pyperf_shuffle_nanobench.json``.
Here are some of the analysis you can do:

Show Benchmark Statistics
~~~~~~~~~~~~~~~~~~~~~~~~~

Output from ``python3 -m pyperf stats pyperf_shuffle_std.json``:

.. literalinclude:: code/pyperf_stats.txt
   :language: text

Show a Histogram
~~~~~~~~~~~~~~~~

It's often interesting to see a histogram, especially to visually find out if there are outliers involved. 
Run ``python3 -m pyperf hist pyperf_shuffle_std.json`` produces this output

.. literalinclude:: code/pyperf_hist.txt
   :language: text


Compare Results
~~~~~~~~~~~~~~~

We have generated two results in the above examples, and we can compare them easily with ``python3 -m pyperf compare_to a.json b.json``:

.. literalinclude:: code/pyperf_compare_to.txt
   :language: text

For more information of pyperfs analysis capability, please see `pyperf - Analyze benchmark results <https://pyperf.readthedocs.io/en/latest/analyze.html>`_.
