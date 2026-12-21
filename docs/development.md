# Development and testing

[Set up your checkout](contributing.md#initial-setup) before building the
library or running tests.

## Working on the C++ Library

Building the project requires a C++20-capable C++ compiler and
[CMake](https://cmake.org/) 3.28 or newer. Linux also requires the OpenSSL 3
development package.

CI runs offline C++ and Python checks separately from authenticated Resonance
mock tests. Fork PRs stay offline. Wheel and release builds need no IQM
credentials, and ordinary CI does not execute on a QPU. The reusable live
workflow accepts a JSON array of aliases through `iqm-qc-aliases`, for example
`["emerald"]` for a QPU.

### Configure and Build

Use the `release`, `debug`, `coverage` and Linux `sanitizers` CMake presets for
native checks; `lint` prepares static analysis. Each preset has its own build
directory:

```console
cmake --preset release
cmake --build --preset release
ctest --preset release
```

Run the offline installation check with `cmake -P test/install.cmake`. It builds
and installs the device, relocates the installation and tests a separate C
consumer without accessing IQM. CI includes this check on Linux x86 and ARM,
macOS and Windows.

The library and test executables are written under `build/release/`. Use
`cmake --build --preset release --parallel <NUMBER_OF_THREADS>` for a parallel
build. Windows CI checks MSVC in both Release and Debug configurations.

:::{note}
This project uses CMake's
[`FetchContent`](https://cmake.org/cmake/help/latest/module/FetchContent.html)
module to download and build its dependencies. The first time you configure the
project, you will need an active internet connection to fetch the required
libraries. Subsequent builds will use the cached dependencies.
:::

### Running the C++ Tests and Code Coverage

We use the [GoogleTest](https://google.github.io/googletest/primer.html)
framework for unit testing of the C++ library. All tests are contained in the
`test` directory, which is further divided into:

- **Unit Tests** (`test/unit/`): Self-contained tests that do not require
  external dependencies or a live connection to IQM hardware.
- **Integration Tests** (`test/integration/`): Tests that require a live
  connection to an IQM backend.

You are expected to write tests for any new features you implement and ensure
that all tests pass. Our CI pipeline on GitHub will also run the tests and check
for any failures. It will also collect code coverage information and upload it
to Codecov. Our goal is to have new contributions at least maintain the current
code coverage level, while striving for covering as much of the code as
possible. Try to write meaningful tests that actually test the correctness of
the code and not just exercise the code paths.

To run the tests, use CMake's test runner
[CTest](https://cmake.org/cmake/help/latest/manual/ctest.1.html):

**Running offline tests:**

```console
ctest --preset release
```

**Running only unit tests (no hardware required):**

```console
ctest --test-dir build/release/test/unit --output-on-failure
```

The shared QDMI device conformance suite uses the offline fixture and runs with
`ctest --preset release -R DeviceConformance`. Provider-access tests carry the
`live` CTest label, which normal test presets exclude.

**Running integration tests (requires IQM access):**

Before running the integration tests, make sure you have set the necessary
environment variables:

```console
export IQM_SERVER_URL="https://resonance.iqm.tech"
export IQM_QUANTUM_COMPUTER="emerald:mock"
export IQM_TOKEN="your-api-key"
ctest --test-dir build/release -L live --output-on-failure
```

**Generating code coverage:**

On Linux, use the coverage preset to instrument the native implementation and
run offline tests:

```console
cmake --preset coverage
cmake --build --preset coverage
ctest --preset coverage
```

Collect Python coverage locally with:

```console
uvx nox -s tests-3.14 -- --cov --cov-report=xml:coverage.xml
```

Coverage checks stay offline and do not include live IQM tests.

**Running the tests under sanitizers:**

The device does a fair amount of manual memory work — raw allocations for the
job program and caller-supplied output buffers sized by hand — so it is worth
running the suite under
[AddressSanitizer](https://clang.llvm.org/docs/AddressSanitizer.html) and
[UndefinedBehaviorSanitizer](https://clang.llvm.org/docs/UndefinedBehaviorSanitizer.html)
when touching those paths. Pass the sanitizers you want as a semicolon-separated
list:

```console
cmake -S . -B build-sanitizers -DCMAKE_BUILD_TYPE=Debug -DIQM_QDMI_SANITIZERS="address;undefined"
cmake --build build-sanitizers
ctest --test-dir build-sanitizers -LE live --output-on-failure
```

Use a build directory separate from your regular one: the flags apply to the
external dependencies as well, so switching sanitizers on and off rebuilds
everything.

Supported values are `address`, `undefined`, `thread`, and `memory`. `thread`
and `memory` each need their own build, as neither can be combined with
`address`. On Windows only `address` is available, since MSVC ships no other
sanitizer.

Sanitizer findings abort the process by default, which is what makes them fail
the test suite — an UndefinedBehaviorSanitizer diagnostic otherwise only prints
and leaves the run green. Set `-DIQM_QDMI_SANITIZER_HALT_ON_ERROR=OFF` to
collect every diagnostic in one run instead of stopping at the first.

The same configuration runs in CI for every pull request that touches C++ code.

### C++ Code Formatting and Linting

This project mostly follows the
[LLVM Coding Standard](https://llvm.org/docs/CodingStandards.html), which is a
set of guidelines for writing C++ code. To ensure the quality of the code and
that it conforms to these guidelines, we use:

- [`clang-tidy`](https://clang.llvm.org/extra/clang-tidy/), a static analysis
  tool that checks for common mistakes in C++ code, and
- [`clang-format`](https://clang.llvm.org/docs/ClangFormat.html), a tool that
  automatically formats C++ code according to a given style guide.

Common IDEs like [CLion](https://www.jetbrains.com/clion/) or
[Visual Studio Code](https://code.visualstudio.com/) have plugins that can
automatically run `clang-tidy` on the code and automatically format it with
`clang-format`.

- If you are using CLion, you can configure the project to use the `.clang-tidy`
  and `.clang-format` files in the project root directory.
- If you are using Visual Studio Code, you can install the
  [clangd extension](https://marketplace.visualstudio.com/items?itemName=llvm-vs-code-extensions.vscode-clangd).

They will automatically execute `clang-tidy` on your code and highlight any
issues. In many cases, they also provide quick-fixes for these issues.
Furthermore, they provide a command to automatically format your code according
to the given style.

Our `pre-commit` configuration includes `clang-format`. If you have installed
`prek`, it will automatically run `clang-format` on your code before each
commit. If you do not have `prek` set up, the
[pre-commit.ci](https://pre-commit.ci) bot will run `clang-format` on your code
and automatically format it according to the style guide.

:::{tip}
Remember to pull the changes back into your local repository after the bot has
formatted your code to avoid merge conflicts.
:::

Our CI pipeline will also run `clang-tidy` over the changes in your PR and
report any issues it finds. Due to technical limitations, the workflow can only
post PR comments if the changes are not coming from a fork. If you are working
on a fork, you can still see the `clang-tidy` results in the GitHub Actions logs
or on the workflow summary page.

## Working on the Python Package

The project also comes with a thin Python wrapper around the QDMI device
implementation for easier distribution and integration. The Python package is
located in the `python/` directory.

### Running the Python tests

If you touch the Python package, run the relevant `nox` sessions before opening
or updating a PR.

**Running the full Python test matrix:**

```console
uvx nox -s tests
```

**Running a single Python version locally:**

```console
uvx nox -s tests-3.14
```

**Running minimum-dependency tests:**

The `minimums` session runs the test suite against the minimum supported
dependency versions for a specific Python version.

```console
uvx nox -s minimums-3.14
```

Normal and minimum-version sessions exclude `live` tests, including in a
credentialed shell. Use `uvx nox -s live-tests` for an explicitly selected mock
or QPU. Provide `IQM_TOKEN` or `IQM_TOKENS_FILE` and select the backend with
`IQM_QUANTUM_COMPUTER` (UUID or alias).

### Running the Python examples

Run the full example suite via the dedicated nox session before opening or
updating a PR:

```console
uvx nox -s examples                   # local simulation
uvx nox -s examples -- --backend iqm  # explicit live IQM access
```

For a walkthrough of each example, environment setup, and CLI options, see the
[Examples](examples.md) guide.

If you touch one of these examples, update the corresponding documentation in
[examples.md](examples.md) as part of the same change.

## Working on the Documentation

Install `uv` and put Doxygen 1.15+ on `PATH`. Edit guides in `docs/` and API
docs in public headers and docstrings.

- Build HTML in `docs/_build/html/` with `uvx nox --non-interactive -s docs`.
- Preview locally with `uvx nox -s docs`.
- Check links with `uvx nox -s docs -- -b linkcheck`.

MyST cells run during the build. Tag cells that need credentials or Slurm with
`:tags: [skip-execution]`.
